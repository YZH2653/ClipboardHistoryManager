#define UNICODE
#define _UNICODE
#define WINVER 0x0601
#define _WIN32_WINNT 0x0601
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>
#include "RecordUtils.h"
#include "Storage.h"
#include "WinVTakeover.h"
#include "sqlite3.h"
using namespace std;

static int G_Failed = 0;
static int G_Reproduced = 0;

// 新逻辑断言
static void Check (bool ok, const char* name)
{
    if ( ok )
    {
        printf ("[PASS] %s\n", name);
    }
    else
    {
        printf ("[FAIL] %s\n", name);
        G_Failed++;
    }
}

// 旧缺陷复现断言（true=复现成功，即修复前用例失败的证据）
static void Repro (bool bugPresent, const char* name)
{
    if ( bugPresent )
    {
        printf ("[REPRO] %s 旧缺陷复现（修复前失败证据）\n", name);
        G_Reproduced++;
    }
    else
    {
        printf ("[FAIL] %s 旧缺陷未复现，检查复现代码\n", name);
        G_Failed++;
    }
}

// 校验UTF-8合法性
static bool IsValidUtf8 (const string& text)
{
    size_t i = 0;
    while ( i < text.size () )
    {
        unsigned char ch = (unsigned char)text[i];
        int extra = 0;
        if ( ch < 0x80 ) extra = 0;
        else if ( ( ch & 0xE0 ) == 0xC0 ) extra = 1;
        else if ( ( ch & 0xF0 ) == 0xE0 ) extra = 2;
        else if ( ( ch & 0xF8 ) == 0xF0 ) extra = 3;
        else return false;
        if ( extra > 0 && i + extra >= text.size () )
        {
            return false;
        }
        for ( int k = 1; k <= extra; k++ )
        {
            if ( ( (unsigned char)text[i + k] & 0xC0 ) != 0x80 ) return false;
        }
        i += extra + 1;
    }
    return true;
}

// 旧逻辑：ID不推进（原ClipboardManager构造m_nextId(1)）
static int LegacyNextIdAfterLoad (const vector<ClipRecord>& records)
{
    (void)records;
    return 1;
}

// 旧逻辑：清理死循环（原ClipboardManager::CleanupOldRecords）
static bool LegacyCleanupTerminates (vector<ClipRecord>& records, int maxRecords)
{
    int guard = 0;
    while ( (int)records.size () > maxRecords )
    {
        if ( ++guard > 100000 )
        {
            return false;
        }
        for ( auto it = records.rbegin (); it != records.rend (); ++it )
        {
            if ( !it->isPinned )
            {
                records.erase ( --( it.base () ) );
                break;
            }
        }
    }
    return true;
}

// 旧逻辑：DIB位数据指针错误（原FromBITMAPINFO(pBmi, pData)）
static const BYTE* LegacyDibBits (const void* pData)
{
    return (const BYTE*)pData;
}

// 旧逻辑：按字节硬截断（原strncpy(..., 10000)）
static string LegacyTruncate (const string& text, size_t maxBytes)
{
    string out (maxBytes, 0);
    strncpy (&out[0], text.c_str (), maxBytes);
    return out;
}

// 旧逻辑：只哈希前1024字节（原CaptureImage哈希）
static unsigned int LegacyImageHash (const BYTE* pixels, size_t total)
{
    size_t dataSize = total < 1024 ? total : 1024;
    unsigned int hash = 0;
    for ( size_t i = 0; i < dataSize; i++ )
    {
        hash = hash * 31 + pixels[i];
    }
    return hash;
}

// 旧逻辑：ID撞号时记录静默丢失（原SaveRecords不检查step）
static int LegacySaveSilentLossCount ()
{
    sqlite3* db = NULL;
    sqlite3_open (":memory:", &db);
    sqlite3_exec (db, "CREATE TABLE records (id INTEGER PRIMARY KEY, content TEXT);",
        NULL, NULL, NULL);
    sqlite3_exec (db, "DELETE FROM records;", NULL, NULL, NULL);
    const char* sql = "INSERT INTO records (id, content) VALUES (?, ?);";
    sqlite3_stmt* stmt = NULL;
    sqlite3_prepare_v2 (db, sql, -1, &stmt, NULL);
    sqlite3_bind_int (stmt, 1, 1);
    sqlite3_bind_text (stmt, 2, "first", -1, SQLITE_STATIC);
    sqlite3_step (stmt);   // 旧逻辑不检查返回值
    sqlite3_reset (stmt);
    sqlite3_bind_int (stmt, 1, 1);
    sqlite3_bind_text (stmt, 2, "second", -1, SQLITE_STATIC);
    sqlite3_step (stmt);   // 撞号失败，静默丢失
    sqlite3_finalize (stmt);
    int count = 0;
    sqlite3_exec (db, "SELECT COUNT(*) FROM records;",
        [] (void* data, int argc, char** argv, char**) -> int
        {
            if ( argc > 0 && argv[0] ) *(int*)data = atoi (argv[0]);
            return 0;
        }, &count, NULL);
    sqlite3_close (db);
    return count;
}

// 测试ID分配
static void TestNextId ()
{
    vector<ClipRecord> records;
    Check (ComputeNextId (records) == 1, "next-id-empty-is-1");
    ClipRecord a;
    a.id = 1;
    ClipRecord b;
    b.id = 42;
    ClipRecord c;
    c.id = 7;
    records.push_back (a);
    records.push_back (b);
    records.push_back (c);
    Check (ComputeNextId (records) == 43, "next-id-after-load-no-collision");
    Repro (LegacyNextIdAfterLoad (records) == 1,
        "legacy-id-collision");
}

// 测试清理逻辑
static void TestCleanupRecords ()
{
    vector<ClipRecord> records;
    for ( int i = 1; i <= 8; i++ )
    {
        ClipRecord record;
        record.id = i;
        record.timestampMs = i;
        // 与桥接层一致：新记录插到开头
        records.insert (records.begin (), record);
    }
    vector<ClipRecord> removed = CleanupRecords (records, 5);
    Check (removed.size () == 3, "cleanup-removes-overflow");
    Check (records.size () == 5, "cleanup-keeps-limit");
    Check (removed[0].id == 1, "cleanup-removes-oldest-first");

    // 全置顶：必须有限步退出（旧逻辑死循环）
    vector<ClipRecord> pinned;
    for ( int i = 1; i <= 8; i++ )
    {
        ClipRecord record;
        record.id = i;
        record.isPinned = true;
        pinned.push_back (record);
    }
    vector<ClipRecord> pinnedCopy = pinned;
    bool legacyTerminates = LegacyCleanupTerminates (pinnedCopy, 5);
    Repro (!legacyTerminates, "legacy-cleanup-infinite-loop");
    vector<ClipRecord> pinnedRemoved = CleanupRecords (pinned, 5);
    Check (pinnedRemoved.empty (), "cleanup-all-pinned-removes-none");
    Check (pinned.size () == 8, "cleanup-all-pinned-terminates");
}

// 测试UTF-8截断
static void TestTruncateUtf8 ()
{
    Check (TruncateUtf8Bytes ("abc", 10) == "abc", "utf8-truncate-unchanged");
    string chinese = "\xE4\xB8\xAD\xE6\x96\x87\x61\x62";
    string cut = TruncateUtf8Bytes (chinese, 2);
    Check (cut.empty (), "utf8-truncate-mid-char-backtracks");
    cut = TruncateUtf8Bytes (chinese, 5);
    Check (cut == "\xE4\xB8\xAD", "utf8-truncate-boundary");
    Check (IsValidUtf8 (cut), "utf8-truncate-result-valid");

    // 旧逻辑硬截断产生乱码
    string longText;
    for ( int i = 0; i < 4000; i++ )
    {
        longText += "\xE4\xB8\xAD";
    }
    longText += "abc";
    string legacy = LegacyTruncate (longText, 10000);
    Repro (!IsValidUtf8 (legacy), "legacy-utf8-mojibake");
}

// 测试内容合法性
static void TestIsValidContent ()
{
    Check (!IsValidContent (L""), "invalid-empty");
    Check (!IsValidContent (L"   "), "invalid-blank");
    Check (IsValidContent (L"5"), "valid-single-char");
    Check (IsValidContent (L"a"), "valid-single-letter");
    Check (IsValidContent (L"hello"), "valid-text");
}

// 测试预览生成
static void TestPreview ()
{
    Check (MakePreviewText (L"abc") == L"abc", "preview-short");
    wstring longText (150, L'x');
    wstring preview = MakePreviewText (longText);
    Check (preview.length () == 103, "preview-capped-100");
    Check (preview.substr (100) == L"...", "preview-has-ellipsis");
}

// 测试DIB偏移计算
static void TestDibOffset ()
{
    BITMAPINFOHEADER h32 = { 0 };
    h32.biSize = 40;
    h32.biWidth = 4;
    h32.biHeight = 2;
    h32.biBitCount = 32;
    Check (ComputeDibBitsOffset (h32) == 40, "dib-offset-32bpp");

    BITMAPINFOHEADER h8 = h32;
    h8.biBitCount = 8;
    Check (ComputeDibBitsOffset (h8) == 40 + 256 * 4, "dib-offset-8bpp-palette");

    BITMAPINFOHEADER h8c = h32;
    h8c.biBitCount = 8;
    h8c.biClrUsed = 2;
    Check (ComputeDibBitsOffset (h8c) == 40 + 8, "dib-offset-8bpp-clrused");

    BITMAPINFOHEADER h16 = h32;
    h16.biBitCount = 16;
    h16.biCompression = 3;
    Check (ComputeDibBitsOffset (h16) == 40 + 12, "dib-offset-bitfields");

    // 旧逻辑：整个DIB起始地址当像素（与正确偏移不符=缺陷在）
    Repro (LegacyDibBits (&h8) != (const BYTE*)&h8 + 40 + 1024,
        "legacy-dib-bits-pointer");
}

// 构造8bpp测试DIB
static vector<BYTE> BuildTestDib (bool topDown)
{
    const int width = 4;
    const int height = 2;
    const int rowBytes = 4;
    BITMAPINFOHEADER header = { 0 };
    header.biSize = 40;
    header.biWidth = width;
    header.biHeight = topDown ? -height : height;
    header.biPlanes = 1;
    header.biBitCount = 8;
    header.biSizeImage = rowBytes * height;
    size_t total = 40 + 256 * 4 + rowBytes * height;
    vector<BYTE> dib (total, 0);
    memcpy (dib.data (), &header, 40);
    // 调色板（RGBQUAD顺序B,G,R,A）：红绿蓝黑
    BYTE* palette = dib.data () + 40;
    palette[0] = 0; palette[1] = 0; palette[2] = 255; palette[3] = 0;
    palette[4] = 0; palette[5] = 255; palette[6] = 0; palette[7] = 0;
    palette[8] = 255; palette[9] = 0; palette[10] = 0; palette[11] = 0;
    palette[12] = 0; palette[13] = 0; palette[14] = 0; palette[15] = 0;
    // 像素：首行内存序
    BYTE* pixels = dib.data () + 40 + 1024;
    if ( topDown )
    {
        // 第一行是顶行
        pixels[0] = 0; pixels[1] = 1; pixels[2] = 2; pixels[3] = 3;
        pixels[4] = 3; pixels[5] = 2; pixels[6] = 1; pixels[7] = 0;
    }
    else
    {
        // 第一行是底行
        pixels[0] = 0; pixels[1] = 1; pixels[2] = 2; pixels[3] = 3;
        pixels[4] = 3; pixels[5] = 2; pixels[6] = 1; pixels[7] = 0;
    }
    return dib;
}

// 测试DIB解码（P0-4花屏修复）
static void TestDecodeDib ()
{
    vector<BYTE> dib = BuildTestDib (false);
    Gdiplus::Bitmap* pBitmap = DecodeDibToBitmap (dib.data (), dib.size ());
    Check (pBitmap != NULL, "decode-dib-success");
    if ( pBitmap != NULL )
    {
        Gdiplus::Color topLeft, bottomLeft;
        pBitmap->GetPixel (0, 0, &topLeft);
        pBitmap->GetPixel (0, 1, &bottomLeft);
        // 顶行[3,2,1,0]：左上=索引3=黑
        Check (topLeft.GetR () == 0 && topLeft.GetG () == 0 && topLeft.GetB () == 0,
            "decode-dib-top-left-pixel");
        // 底行[0,1,2,3]：左下=索引0=红
        Check (bottomLeft.GetR () == 255 && bottomLeft.GetG () == 0 && bottomLeft.GetB () == 0,
            "decode-dib-bottom-left-pixel");
        delete pBitmap;
    }

    // 恶意头参数必须被拒绝（防整数回绕溢出）
    BITMAPINFOHEADER bad = { 0 };
    bad.biSize = 40;
    bad.biWidth = 4;
    bad.biHeight = 2;
    bad.biBitCount = 32;
    bad.biClrUsed = 0xFFFFFFFF;
    size_t badOffset = ComputeDibBitsOffset (bad);
    Check (badOffset == (size_t)-1, "dib-invalid-clrused-rejected");
    vector<BYTE> badDib (128, 0);
    memcpy (badDib.data (), &bad, 40);
    Check (DecodeDibToBitmap (badDib.data (), badDib.size ()) == NULL,
        "decode-dib-invalid-header-rejected");

    // 自顶向下DIB不能上下翻转
    vector<BYTE> dibTop = BuildTestDib (true);
    Gdiplus::Bitmap* pTop = DecodeDibToBitmap (dibTop.data (), dibTop.size ());
    Check (pTop != NULL, "decode-dib-topdown-success");
    if ( pTop != NULL )
    {
        Gdiplus::Color topLeft;
        pTop->GetPixel (0, 0, &topLeft);
        // 顶行[0,1,2,3]：左上=索引0=红
        Check (topLeft.GetR () == 255 && topLeft.GetG () == 0 && topLeft.GetB () == 0,
            "decode-dib-topdown-not-flipped");
        delete pTop;
    }
}

// 测试图像去重键
static void TestImageDedupKey ()
{
    vector<BYTE> pixelsA (2048, 0x11);
    vector<BYTE> pixelsB (2048, 0x11);
    pixelsB[1500] = 0x22;
    unsigned long long sumA = ComputeImageChecksum (pixelsA.data (), pixelsA.size (), 4, 2);
    unsigned long long sumB = ComputeImageChecksum (pixelsB.data (), pixelsB.size (), 4, 2);
    Check (sumA == ComputeImageChecksum (pixelsA.data (), pixelsA.size (), 4, 2),
        "image-checksum-stable");
    Check (sumA != sumB, "image-checksum-differs-full-buffer");

    wstring keyA = MakeImageDedupKey (4, 2, sumA);
    wstring keyB = MakeImageDedupKey (4, 2, sumB);
    Check (keyA != keyB, "image-dedup-key-differs");

    // 旧逻辑：只哈希前1024字节，两张不同图同哈希
    Repro (LegacyImageHash (pixelsA.data (), pixelsA.size ())
        == LegacyImageHash (pixelsB.data (), pixelsB.size ()),
        "legacy-image-hash-collision");
}

// 测试保存丢数据（P0-1丢记录根因）
static void TestLegacySilentLoss ()
{
    int count = LegacySaveSilentLossCount ();
    Repro (count == 1, "legacy-save-silent-loss");
}

// 测试存储：迁移 + 增量CRUD
static void TestStorage ()
{
    wchar_t tempPath[MAX_PATH];
    GetTempPathW (MAX_PATH, tempPath);
    wstring root = wstring (tempPath) + L"chm_test_storage";
    wstring exeDir = root + L"\\exe";
    wstring appData = root + L"\\appdata";
    // 清理上次残留
    string removeCmd = "rmdir /s /q \"" + wstring_to_string (root) + "\"";
    system (removeCmd.c_str ());
    CreateDirectoryW (root.c_str (), NULL);
    CreateDirectoryW (exeDir.c_str (), NULL);
    CreateDirectoryW (appData.c_str (), NULL);
    wstring oldClips = exeDir + L"\\clips";
    CreateDirectoryW (oldClips.c_str (), NULL);

    // 构造v1旧库（秒级时间戳）
    string dbPath = wstring_to_utf8 (oldClips) + "\\history.db";
    sqlite3* db = NULL;
    Check (sqlite3_open (dbPath.c_str (), &db) == SQLITE_OK, "storage-fixture-db-open");
    sqlite3_exec (db, "CREATE TABLE records (id INTEGER PRIMARY KEY, type INTEGER, "
        "content TEXT, preview TEXT, filePath TEXT, timestamp INTEGER, isPinned INTEGER);",
        NULL, NULL, NULL);
    sqlite3_exec (db, "CREATE TABLE settings (key TEXT PRIMARY KEY, value INTEGER);",
        NULL, NULL, NULL);
    sqlite3_exec (db, "INSERT INTO records VALUES (1, 0, 'aaa', 'aaa', '', 1700000000, 0);"
        "INSERT INTO records VALUES (2, 0, 'bbb', 'bbb', '', 1700000100, 1);"
        "INSERT INTO records VALUES (3, 0, 'ccc', 'ccc', '', 1700000200, 0);",
        NULL, NULL, NULL);
    sqlite3_close (db);

    SetEnvironmentVariableW (L"LOCALAPPDATA", appData.c_str ());
    Storage storage;
    storage.SetExeDir (exeDir);
    Check (storage.Initialize (), "storage-init");
    Check (storage.GetDataDir () == appData + L"\\ClipboardHistoryManager\\data",
        "storage-data-dir-localappdata");
    Check (GetFileAttributesW (oldClips.c_str ()) == INVALID_FILE_ATTRIBUTES,
        "storage-old-clips-migrated");

    // 迁移结果：毫秒时间戳 + user_version
    string newDbPath = wstring_to_utf8 (storage.GetDataDir ()) + "\\clips\\history.db";
    sqlite3* newDb = NULL;
    sqlite3_open (newDbPath.c_str (), &newDb);
    int version = 0;
    sqlite3_exec (newDb, "PRAGMA user_version;",
        [] (void* data, int argc, char** argv, char**) -> int
        {
            if ( argc > 0 && argv[0] ) *(int*)data = atoi (argv[0]);
            return 0;
        }, &version, NULL);
    Check (version == 2, "storage-schema-version-2");
    long long ts1 = 0;
    sqlite3_exec (newDb, "SELECT timestamp FROM records WHERE id = 1;",
        [] (void* data, int argc, char** argv, char**) -> int
        {
            if ( argc > 0 && argv[0] ) *(long long*)data = atoll (argv[0]);
            return 0;
        }, &ts1, NULL);
    Check (ts1 == 1700000000000LL, "storage-timestamp-migrated-ms");
    int indexCount = 0;
    sqlite3_exec (newDb, "SELECT COUNT(*) FROM sqlite_master "
        "WHERE type='index' AND name='idx_records_timestamp';",
        [] (void* data, int argc, char** argv, char**) -> int
        {
            if ( argc > 0 && argv[0] ) *(int*)data = atoi (argv[0]);
            return 0;
        }, &indexCount, NULL);
    Check (indexCount == 1, "storage-timestamp-index");
    sqlite3_close (newDb);

    // 增量CRUD
    vector<ClipRecord> records;
    storage.LoadRecords (records);
    Check (records.size () == 3, "storage-load-3-rows");
    Check (ComputeNextId (records) == 4, "storage-next-id-after-load");

    ClipRecord fresh;
    fresh.id = 4;
    fresh.type = CLIP_TEXT;
    fresh.content = L"ddd";
    fresh.preview = L"ddd";
    fresh.timestampMs = 1700000300000LL;
    Check (storage.InsertRecord (fresh), "storage-insert-record");
    records.clear ();
    storage.LoadRecords (records);
    Check (records.size () == 4, "storage-insert-persisted");

    Check (storage.UpdateRecordPin (4, true), "storage-update-pin");
    records.clear ();
    storage.LoadRecords (records);
    bool pinnedFound = false;
    for ( const auto& record : records )
    {
        if ( record.id == 4 && record.isPinned ) pinnedFound = true;
    }
    Check (pinnedFound, "storage-pin-persisted");

    Check (storage.DeleteRecordById (4), "storage-delete-record");
    records.clear ();
    storage.LoadRecords (records);
    Check (records.size () == 3, "storage-delete-persisted");

    // 撞号插入必须显式失败，不再静默丢失
    ClipRecord conflict;
    conflict.id = 1;
    conflict.content = L"conflict";
    conflict.timestampMs = 1700000400000LL;
    Check (!storage.InsertRecord (conflict), "storage-insert-conflict-fails-loud");

    vector<int> ids;
    ids.push_back (1);
    ids.push_back (2);
    Check (storage.DeleteRecordsByIds (ids) == 2, "storage-batch-delete");
    Check (storage.ClearAllRows (), "storage-clear-all");
    records.clear ();
    storage.LoadRecords (records);
    Check (records.empty (), "storage-clear-persisted");
}

// 测试Win+V组合键跟踪（接管逻辑核心）
static void TestWinVTracker ()
{
    WinVTracker tracker;
    bool show = false;
    // 纯V不拦截
    Check (!tracker.OnKey ('V', true, false, show) && !show,
        "winv-plain-v-passthrough");
    // Win按下放行
    Check (!tracker.OnKey (VK_LWIN, true, false, show),
        "winv-win-down-passthrough");
    // Win+V拦截并触发一次
    Check (tracker.OnKey ('V', true, false, show) && show,
        "winv-chord-swallow-and-show");
    // 长按重复只吞不触发
    Check (tracker.OnKey ('V', true, false, show) && !show,
        "winv-repeat-no-show");
    // V抬起吞掉
    Check (tracker.OnKey ('V', false, false, show),
        "winv-v-up-swallowed");
    // 组合后的Win抬起吞掉防开始菜单
    Check (tracker.OnKey (VK_LWIN, false, false, show),
        "winv-win-up-swallowed");
    // 无组合的Win抬起放行
    Check (!tracker.OnKey (VK_LWIN, true, false, show),
        "winv-win-down-2");
    Check (!tracker.OnKey (VK_LWIN, false, false, show),
        "winv-win-up-passthrough");
    // 注入按键同样拦截（屏幕键盘/自动化行为一致）
    WinVTracker injected;
    injected.OnKey (VK_LWIN, true, false, show);
    Check (injected.OnKey ('V', true, true, show) && show,
        "winv-injected-v-intercepted");
    // Win+A等其他组合放行
    WinVTracker other;
    other.OnKey (VK_LWIN, true, false, show);
    Check (!other.OnKey ('A', true, false, show) && !show,
        "winv-win-a-passthrough");
}

int main ()
{
    printf ("==== ClipboardHistoryManager unit tests ====\n");
    Gdiplus::GdiplusStartupInput gdiplusInput;
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartup (&gdiplusToken, &gdiplusInput, NULL);

    TestNextId ();
    TestCleanupRecords ();
    TestTruncateUtf8 ();
    TestIsValidContent ();
    TestPreview ();
    TestDibOffset ();
    TestDecodeDib ();
    TestImageDedupKey ();
    TestLegacySilentLoss ();
    TestStorage ();
    TestWinVTracker ();

    Gdiplus::GdiplusShutdown (gdiplusToken);
    printf ("==== 复现旧缺陷 %d 项，失败 %d 项 ====\n", G_Reproduced, G_Failed);
    return G_Failed > 0 ? 1 : 0;
}
