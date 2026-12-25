#pragma once
#define UNICODE
#define _UNICODE
#define WINVER 0x0601
#define _WIN32_WINNT 0x0601
#include <windows.h>
using namespace std;

// Win+V组合键状态跟踪（纯逻辑）
struct WinVTracker
{
    bool WinDown = false;       // Win键是否按下
    bool ChordSwallowed = false; // 是否已吞掉组合键

    // 处理按键，返回是否吞掉
    bool OnKey (DWORD vkCode, bool isDown, bool isInjected, bool& showOutput);
};

// 通知主窗口显示（由桥接层注册回调）
typedef void (*WinVShowCallback) ();

// 设置显示回调
void SetWinVShowCallback (WinVShowCallback callback);

// 触发显示回调
void NotifyWinVShow ();

// 提权辅助进程入口（消息循环+钩子，阻塞到退出）
int RunWinVHelper ();
