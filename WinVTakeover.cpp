#define UNICODE
#define _UNICODE
#define WINVER 0x0601
#define _WIN32_WINNT 0x0601
#include <windows.h>
#include <shellapi.h>
#include "WinVTakeover.h"
#include "Logger.h"
using namespace std;

// 主程序监听窗口消息号
static UINT G_MsgWinVShow = 0;
// 显示回调
static WinVShowCallback G_ShowCallback = NULL;
// 钩子状态跟踪
static WinVTracker G_Tracker;
// 主窗口缓存
static HWND G_MainWndCache = NULL;

// 处理按键，返回是否吞掉
bool WinVTracker::OnKey (DWORD vkCode, bool isDown, bool isInjected, bool& showOutput)
{
    showOutput = false;
    (void)isInjected;
    if ( vkCode == VK_LWIN || vkCode == VK_RWIN )
    {
        if ( isDown )
        {
            WinDown = true;
            return false;
        }
        WinDown = false;
        // 吞掉被拦组合后的Win抬起，防开始菜单弹出
        if ( ChordSwallowed )
        {
            ChordSwallowed = false;
            return true;
        }
        return false;
    }
    if ( vkCode == 'V' )
    {
        if ( isDown && WinDown )
        {
            if ( !ChordSwallowed )
            {
                ChordSwallowed = true;
                showOutput = true;
            }
            return true;
        }
        if ( !isDown && ChordSwallowed )
        {
            return true;
        }
    }
    return false;
}

// 设置显示回调
void SetWinVShowCallback (WinVShowCallback callback)
{
    G_ShowCallback = callback;
}

// 触发显示回调
void NotifyWinVShow ()
{
    if ( G_ShowCallback != NULL )
    {
        G_ShowCallback ();
    }
}

// 查找主程序监听窗口
static HWND FindMainWindow ()
{
    if ( G_MainWndCache != NULL && IsWindow (G_MainWndCache) )
    {
        return G_MainWndCache;
    }
    G_MainWndCache = FindWindowExW (
        HWND_MESSAGE, NULL, L"ClipMonitor", NULL);
    return G_MainWndCache;
}

// 低级键盘钩子过程
static LRESULT CALLBACK LowLevelKeyboardProc (
    int code, WPARAM wParam, LPARAM lParam)
{
    static int G_KeyEventLog = 0;
    if ( code == HC_ACTION )
    {
        KBDLLHOOKSTRUCT* pInfo = (KBDLLHOOKSTRUCT*)lParam;
        bool isDown = ( wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN );
        bool isInjected = ( pInfo->flags & LLKHF_INJECTED ) != 0;
        // 前几个按键诊断，证明钩子在收事件
        if ( G_KeyEventLog < 3 )
        {
            LogMessage ("Key event vk=%lu down=%d",
                (unsigned long)pInfo->vkCode, isDown ? 1 : 0);
            G_KeyEventLog++;
        }
        bool showOutput = false;
        if ( G_Tracker.OnKey (pInfo->vkCode, isDown, isInjected, showOutput) )
        {
            if ( showOutput )
            {
                LogMessage ("WinV intercepted vk=%lu", (unsigned long)pInfo->vkCode);
                HWND hMain = FindMainWindow ();
                if ( hMain != NULL )
                {
                    PostMessageW (hMain, G_MsgWinVShow, 0, 0);
                }
                else
                {
                    LogMessage ("Main window not found");
                }
            }
            return 1;
        }
    }
    return CallNextHookEx (NULL, code, wParam, lParam);
}

// 提权辅助进程入口（消息循环+钩子，阻塞到退出）
int RunWinVHelper ()
{
    // 初始化日志（与主程序同目录）
    wchar_t appData[MAX_PATH];
    DWORD len = GetEnvironmentVariableW (L"LOCALAPPDATA", appData, MAX_PATH);
    if ( len > 0 && len < MAX_PATH )
    {
        LogInit (wstring (appData)
            + L"\\ClipboardHistoryManager\\logs");
    }
    G_MsgWinVShow = RegisterWindowMessageW (
        L"ClipboardHistoryManager_WinVShow");

    // 单实例互斥
    HANDLE hMutex = CreateMutexW (NULL, FALSE,
        L"Local\\ClipboardHistoryManager.WinVHelper");
    if ( hMutex == NULL )
    {
        return 1;
    }
    if ( GetLastError () == ERROR_ALREADY_EXISTS )
    {
        CloseHandle (hMutex);
        return 0;
    }

    // 停止事件（主进程置位）
    HANDLE hStop = CreateEventW (NULL, TRUE, FALSE,
        L"Local\\ClipboardHistoryManager.WinVStop");
    if ( hStop == NULL )
    {
        CloseHandle (hMutex);
        return 1;
    }

    HHOOK hHook = SetWindowsHookExW (
        WH_KEYBOARD_LL, LowLevelKeyboardProc, GetModuleHandle (NULL), 0);
    if ( hHook == NULL )
    {
        LogMessage ("Install keyboard hook failed: %lu", GetLastError ());
        CloseHandle (hStop);
        CloseHandle (hMutex);
        return 2;
    }
    LogMessage ("WinV helper started, hook installed");

    // 消息泵+停止事件等待
    while ( true )
    {
        DWORD waitResult = MsgWaitForMultipleObjects (
            1, &hStop, FALSE, INFINITE, QS_ALLINPUT);
        if ( waitResult == WAIT_OBJECT_0 )
        {
            break;
        }
        if ( waitResult == WAIT_OBJECT_0 + 1 )
        {
            MSG msg;
            while ( PeekMessage (&msg, NULL, 0, 0, PM_REMOVE) )
            {
                if ( msg.message == WM_QUIT )
                {
                    goto done;
                }
                TranslateMessage (&msg);
                DispatchMessage (&msg);
            }
        }
    }
done:
    UnhookWindowsHookEx (hHook);
    CloseHandle (hStop);
    CloseHandle (hMutex);
    return 0;
}

// 辅助进程入口（FFI导出，供Rust的--winv-helper模式调用）
extern "C" __declspec(dllexport)
int FfiWinVHelperMain ()
{
    return RunWinVHelper ();
}

// 查询接管是否激活
extern "C" __declspec(dllexport)
bool FfiWinVTakeoverActive ()
{
    HANDLE hMutex = OpenMutexW (
        SYNCHRONIZE, FALSE, L"Local\\ClipboardHistoryManager.WinVHelper");
    if ( hMutex == NULL )
    {
        return false;
    }
    CloseHandle (hMutex);
    return true;
}

// 开启接管（请求提权辅助进程）
extern "C" __declspec(dllexport)
bool FfiWinVTakeoverEnable ()
{
    if ( FfiWinVTakeoverActive () )
    {
        return true;
    }
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW (NULL, exePath, MAX_PATH);
    SHELLEXECUTEINFOW sei = { 0 };
    sei.cbSize = sizeof (sei);
    sei.lpVerb = L"runas";
    sei.lpFile = exePath;
    sei.lpParameters = L"--winv-helper";
    sei.nShow = SW_HIDE;
    if ( !ShellExecuteExW (&sei) )
    {
        LogMessage ("WinV helper launch failed: %lu", GetLastError ());
        return false;
    }
    // 等待辅助进程就绪
    for ( int i = 0; i < 25; i++ )
    {
        if ( FfiWinVTakeoverActive () )
        {
            LogMessage ("WinV takeover enabled");
            return true;
        }
        Sleep ( 200 );
    }
    LogMessage ("WinV helper not ready in time");
    return false;
}

// 关闭接管（通知辅助进程退出）
extern "C" __declspec(dllexport)
bool FfiWinVTakeoverDisable ()
{
    HANDLE hStop = OpenEventW (EVENT_MODIFY_STATE, FALSE,
        L"Local\\ClipboardHistoryManager.WinVStop");
    if ( hStop != NULL )
    {
        SetEvent (hStop);
        CloseHandle (hStop);
    }
    for ( int i = 0; i < 15; i++ )
    {
        if ( !FfiWinVTakeoverActive () )
        {
            LogMessage ("WinV takeover disabled");
            return true;
        }
        Sleep ( 200 );
    }
    return false;
}

// 注册显示回调（FFI导出）
extern "C" __declspec(dllexport)
void FfiSetWinVCallback (WinVShowCallback callback)
{
    SetWinVShowCallback (callback);
}
