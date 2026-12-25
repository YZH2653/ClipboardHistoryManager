#include <windows.h>
#include <cstdint>
#include <cstdlib>
#include <cwctype>
#include <string>
#include <vector>
#include <unordered_map>
#include "ClipboardManager.h"
#include "RecordUtils.h"
#include "Storage.h"
#include "Logger.h"
#include "WinVTakeover.h"
using namespace std;

// 全局后端实例
static ClipboardManager G_ClipManager;
static Storage G_Storage;
static vector<ClipRecord> G_Records;
static unordered_map<wstring, int> G_DedupKeys;
static CRITICAL_SECTION G_RecordsLock;
static bool G_Initialized = false;
static HWND G_HiddenWnd = NULL;
static HANDLE G_ClipThread = NULL;
static DWORD G_ClipThreadId = 0;
static int G_NextId = 1;
static int G_MaxRecords = 1000;
static int64_t G_Revision = 1;
static UINT G_MsgWinVShow = 0;

// FFI 瘦身记录结构
struct FFISlimRecord
{
    int64_t Id;
    int Type;
    char Preview[401];
    int64_t TimestampMs;
    bool IsPinned;
};

// FFI 设置结构
struct FFISettings
{
    int RetentionDays;
    int MaxRecords;
    bool AutoStart;
    bool MinimizeToTray;
};

// 宽字符串转UTF-8
static string WstringToUtf8 (const wstring& ws)
{
    if (ws.empty ()) return "";
    int len = WideCharToMultiByte (CP_UTF8, 0, ws.c_str (),
        (int)ws.size (), NULL, 0, NULL, NULL);
    string result (len, 0);
    WideCharToMultiByte (CP_UTF8, 0, ws.c_str (),
        (int)ws.size (), &result[0], len, NULL, NULL);
    return result;
}

// UTF-8转宽字符串
static wstring Utf8ToWstring (const string& s)
{
    if (s.empty ()) return L"";
    int len = MultiByteToWideChar (CP_UTF8, 0, s.c_str (),
        (int)s.size (), NULL, 0);
    wstring result (len, 0);
    MultiByteToWideChar (CP_UTF8, 0, s.c_str (),
        (int)s.size (), &result[0], len);
    return result;
}

// 宽字符串转小写
static wstring ToLowerW (const wstring& text)
{
    wstring result = text;
    for ( auto& ch : result )
    {
        ch = (wchar_t)towlower (ch);
    }
    return result;
}

// 填充瘦身记录（需持有锁）
static void FillSlimRecord (const ClipRecord& record, FFISlimRecord* out)
{
    out->Id = record.id;
    out->Type = ( record.type == CLIP_TEXT ) ? 0 : 1;
    string previewUtf8 = WstringToUtf8 (record.preview);
    previewUtf8 = TruncateUtf8Bytes (previewUtf8, 400);
    memset (out->Preview, 0, sizeof (out->Preview));
    memcpy (out->Preview, previewUtf8.c_str (), previewUtf8.size ());
    out->TimestampMs = record.timestampMs;
    out->IsPinned = record.isPinned;
}

// 减少去重键计数（归零则移除）
static void ReleaseDedupKey (const wstring& key)
{
    if ( key.empty () )
    {
        return;
    }
    auto it = G_DedupKeys.find (key);
    if ( it != G_DedupKeys.end () )
    {
        it->second--;
        if ( it->second <= 0 )
        {
            G_DedupKeys.erase (it);
        }
    }
}

// 处理捕获到的新记录
static void StoreNewRecord (ClipRecord& record)
{
    vector<ClipRecord> evicted;
    EnterCriticalSection (&G_RecordsLock);
    // 去重命中则丢弃
    if ( !record.dedupKey.empty () && G_DedupKeys[record.dedupKey] > 0 )
    {
        LeaveCriticalSection (&G_RecordsLock);
        if ( record.type == CLIP_IMAGE && !record.filePath.empty () )
        {
            DeleteFileW (record.filePath.c_str ());
        }
        return;
    }
    record.id = G_NextId++;
    if ( !record.dedupKey.empty () )
    {
        G_DedupKeys[record.dedupKey]++;
    }
    G_Records.insert (G_Records.begin (), record);
    evicted = CleanupRecords (G_Records, G_MaxRecords);
    for ( auto& item : evicted )
    {
        ReleaseDedupKey (item.dedupKey);
    }
    // 写库失败则回滚内存，保证一致
    if ( !G_Storage.InsertRecord (record) )
    {
        LogMessage ("InsertRecord failed, rollback memory id=%d", record.id);
        G_Records.erase (G_Records.begin ());
        ReleaseDedupKey (record.dedupKey);
        // 被挤出的记录放回
        for ( auto it = evicted.rbegin (); it != evicted.rend (); ++it )
        {
            G_Records.push_back (*it);
            if ( !it->dedupKey.empty () )
            {
                G_DedupKeys[it->dedupKey]++;
            }
        }
        LeaveCriticalSection (&G_RecordsLock);
        return;
    }
    for ( auto& item : evicted )
    {
        G_Storage.DeleteRecordFile (item);
        G_Storage.DeleteRecordById (item.id);
    }
    G_Revision++;
    LeaveCriticalSection (&G_RecordsLock);
}

// 隐藏窗口过程
static LRESULT CALLBACK HiddenWndProc (
    HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if ( msg == WM_CLIPBOARDUPDATE )
    {
        ClipRecord record;
        if ( G_ClipManager.CaptureNewRecord (record) )
        {
            StoreNewRecord (record);
        }
        return 0;
    }
    if ( msg == G_MsgWinVShow )
    {
        // 辅助进程拦到Win+V，唤起主窗口
        LogMessage ("WinV show requested");
        NotifyWinVShow ();
        return 0;
    }
    if ( msg == WM_DESTROY )
    {
        PostQuitMessage (0);
        return 0;
    }
    return DefWindowProc (hWnd, msg, wParam, lParam);
}

// 剪贴板监听线程
static DWORD WINAPI ClipThreadProc (LPVOID lpParam)
{
    WNDCLASSEX wc = { 0 };
    wc.cbSize = sizeof (WNDCLASSEX);
    wc.lpfnWndProc = HiddenWndProc;
    wc.hInstance = GetModuleHandle (NULL);
    wc.lpszClassName = L"ClipMonitor";
    RegisterClassEx (&wc);

    G_HiddenWnd = CreateWindowEx (0, L"ClipMonitor", L"",
        0, 0, 0, 0, 0, HWND_MESSAGE, NULL,
        GetModuleHandle (NULL), NULL);
    if ( !G_HiddenWnd )
    {
        LogMessage ("CreateWindowEx failed: %lu", GetLastError ());
        return 1;
    }

    // 唯一的监听注册点
    G_ClipManager.Initialize (G_HiddenWnd);

    MSG msg;
    while ( GetMessage (&msg, NULL, 0, 0) )
    {
        TranslateMessage (&msg);
        DispatchMessage (&msg);
    }

    if ( G_HiddenWnd )
    {
        RemoveClipboardFormatListener (G_HiddenWnd);
        DestroyWindow (G_HiddenWnd);
        G_HiddenWnd = NULL;
    }
    return 0;
}

// 初始化后端
extern "C" __declspec(dllexport)
bool FfiInitialize (const char* rootDirUtf8)
{
    if ( G_Initialized ) return true;

    InitializeCriticalSection (&G_RecordsLock);
    G_MsgWinVShow = RegisterWindowMessageW (
        L"ClipboardHistoryManager_WinVShow");

    wstring exeDir = Utf8ToWstring (string (rootDirUtf8));
    G_Storage.SetExeDir (exeDir);
    if ( !G_Storage.Initialize () )
    {
        LogMessage ("Storage initialize failed");
        return false;
    }

    G_ClipManager.SetDataDir (G_Storage.GetDataDir ());
    G_ClipManager.InitializeGdiplus ();

    int retention = 3, maxRec = 1000;
    G_Storage.LoadSettings (retention, maxRec);
    G_MaxRecords = maxRec;

    G_Storage.LoadRecords (G_Records);
    G_NextId = ComputeNextId (G_Records);
    for ( auto& record : G_Records )
    {
        if ( !record.dedupKey.empty () )
        {
            G_DedupKeys[record.dedupKey]++;
        }
    }
    int beforeCount = (int)G_Records.size ();
    G_Storage.DeleteExpiredRecords (G_Records, retention);
    if ( (int)G_Records.size () < beforeCount )
    {
        G_DedupKeys.clear ();
        for ( auto& record : G_Records )
        {
            if ( !record.dedupKey.empty () )
            {
                G_DedupKeys[record.dedupKey]++;
            }
        }
    }

    G_ClipThread = CreateThread (
        NULL, 0, ClipThreadProc, NULL, 0, &G_ClipThreadId);

    G_Initialized = true;
    LogMessage ("Backend initialized, nextId=%d", G_NextId);
    return true;
}

// 关闭后端
extern "C" __declspec(dllexport)
void FfiShutdown ()
{
    if ( !G_Initialized ) return;

    // 线程消息与窗口消息双保险，确保线程退出
    if ( G_ClipThreadId != 0 )
    {
        PostThreadMessage (G_ClipThreadId, WM_QUIT, 0, 0);
    }
    if ( G_HiddenWnd )
    {
        PostMessage (G_HiddenWnd, WM_CLOSE, 0, 0);
    }
    if ( G_ClipThread )
    {
        DWORD waitResult = WaitForSingleObject (G_ClipThread, 3000);
        if ( waitResult == WAIT_OBJECT_0 )
        {
            CloseHandle (G_ClipThread);
            G_ClipThread = NULL;
            G_ClipManager.ShutdownGdiplus ();
        }
        else
        {
            LogMessage ("Clip thread shutdown timeout");
        }
        // 临界区不销毁：退出期间命令线程可能仍在使用，交由进程回收
    }
    G_Initialized = false;
}

// 获取修订号
extern "C" __declspec(dllexport)
int64_t FfiGetRevision ()
{
    EnterCriticalSection (&G_RecordsLock);
    int64_t revision = G_Revision;
    LeaveCriticalSection (&G_RecordsLock);
    return revision;
}

// 获取所有记录（瘦身）
extern "C" __declspec(dllexport)
int FfiGetRecords (FFISlimRecord* outRecords, int maxCount)
{
    EnterCriticalSection (&G_RecordsLock);
    int count = (int)G_Records.size ();
    if ( count > maxCount ) count = maxCount;
    for ( int i = 0; i < count; i++ )
    {
        FillSlimRecord (G_Records[i], &outRecords[i]);
    }
    LeaveCriticalSection (&G_RecordsLock);
    return count;
}

// 按关键字搜索记录（瘦身）
extern "C" __declspec(dllexport)
int FfiSearchRecords (const char* keywordUtf8,
    FFISlimRecord* outRecords, int maxCount)
{
    wstring keyword = ToLowerW (Utf8ToWstring (string (keywordUtf8)));
    EnterCriticalSection (&G_RecordsLock);
    int count = 0;
    for ( const auto& record : G_Records )
    {
        if ( count >= maxCount ) break;
        wstring content = ToLowerW (record.content);
        if ( content.find (keyword) != wstring::npos )
        {
            FillSlimRecord (record, &outRecords[count]);
            count++;
        }
    }
    LeaveCriticalSection (&G_RecordsLock);
    return count;
}

// 获取记录正文（堆分配UTF-8）
extern "C" __declspec(dllexport)
char* FfiGetRecordContent (int64_t id)
{
    wstring content;
    EnterCriticalSection (&G_RecordsLock);
    for ( const auto& record : G_Records )
    {
        if ( record.id == id )
        {
            content = record.content;
            break;
        }
    }
    LeaveCriticalSection (&G_RecordsLock);
    if ( content.empty () ) return NULL;
    string utf8 = WstringToUtf8 (content);
    char* result = (char*)malloc (utf8.size () + 1);
    if ( result == NULL ) return NULL;
    memcpy (result, utf8.c_str (), utf8.size () + 1);
    return result;
}

// 释放堆分配字符串
extern "C" __declspec(dllexport)
void FfiFreeString (char* ptr)
{
    free (ptr);
}

// 删除记录
extern "C" __declspec(dllexport)
bool FfiDeleteRecord (int64_t id)
{
    EnterCriticalSection (&G_RecordsLock);
    for ( auto it = G_Records.begin (); it != G_Records.end (); ++it )
    {
        if ( it->id == id )
        {
            G_Storage.DeleteRecordFile (*it);
            ReleaseDedupKey (it->dedupKey);
            G_Records.erase (it);
            G_Storage.DeleteRecordById ((int)id);
            G_Revision++;
            LeaveCriticalSection (&G_RecordsLock);
            return true;
        }
    }
    LeaveCriticalSection (&G_RecordsLock);
    return false;
}

// 切换置顶
extern "C" __declspec(dllexport)
bool FfiTogglePin (int64_t id)
{
    bool result = false;
    EnterCriticalSection (&G_RecordsLock);
    for ( auto& record : G_Records )
    {
        if ( record.id == id )
        {
            record.isPinned = !record.isPinned;
            G_Storage.UpdateRecordPin ((int)id, record.isPinned);
            G_Revision++;
            result = record.isPinned;
            break;
        }
    }
    LeaveCriticalSection (&G_RecordsLock);
    return result;
}

// 批量删除
extern "C" __declspec(dllexport)
int FfiBatchDelete (const int64_t* ids, int count)
{
    vector<int> deletedIds;
    EnterCriticalSection (&G_RecordsLock);
    for ( int i = 0; i < count; i++ )
    {
        for ( auto it = G_Records.begin (); it != G_Records.end (); ++it )
        {
            if ( it->id == ids[i] )
            {
                G_Storage.DeleteRecordFile (*it);
                ReleaseDedupKey (it->dedupKey);
                deletedIds.push_back ((int)it->id);
                G_Records.erase (it);
                break;
            }
        }
    }
    if ( !deletedIds.empty () )
    {
        G_Storage.DeleteRecordsByIds (deletedIds);
        G_Revision++;
    }
    LeaveCriticalSection (&G_RecordsLock);
    return (int)deletedIds.size ();
}

// 清空所有记录
extern "C" __declspec(dllexport)
void FfiClearAll ()
{
    EnterCriticalSection (&G_RecordsLock);
    for ( auto& record : G_Records )
    {
        G_Storage.DeleteRecordFile (record);
    }
    G_Records.clear ();
    G_DedupKeys.clear ();
    G_Storage.ClearAllRows ();
    G_Revision++;
    LeaveCriticalSection (&G_RecordsLock);
}

// 按上限裁剪记录（需持有锁）
static void TrimToMaxRecords ()
{
    vector<ClipRecord> evicted = CleanupRecords (G_Records, G_MaxRecords);
    for ( auto& item : evicted )
    {
        ReleaseDedupKey (item.dedupKey);
        G_Storage.DeleteRecordFile (item);
        G_Storage.DeleteRecordById (item.id);
    }
    if ( !evicted.empty () )
    {
        G_Revision++;
    }
}

// 获取设置
extern "C" __declspec(dllexport)
void FfiGetSettings (FFISettings* settings)
{
    int retention = 3, maxRec = 1000;
    bool autoStart = false, minimizeToTray = true;
    G_Storage.LoadSettings (retention, maxRec);
    G_Storage.LoadAutoStartSetting (autoStart);
    G_Storage.LoadMinimizeToTraySetting (minimizeToTray);
    settings->RetentionDays = retention;
    settings->MaxRecords = maxRec;
    settings->AutoStart = autoStart;
    settings->MinimizeToTray = minimizeToTray;
}

// 保存设置
extern "C" __declspec(dllexport)
void FfiSaveSettings (const FFISettings* settings)
{
    G_Storage.SaveSettings (settings->RetentionDays, settings->MaxRecords);
    G_Storage.SaveAutoStartSetting (settings->AutoStart);
    G_Storage.SaveMinimizeToTraySetting (settings->MinimizeToTray);
    EnterCriticalSection (&G_RecordsLock);
    G_MaxRecords = settings->MaxRecords;
    // 上限调低时立即生效
    TrimToMaxRecords ();
    LeaveCriticalSection (&G_RecordsLock);
    Storage::SetAutoStart (settings->AutoStart);
}
