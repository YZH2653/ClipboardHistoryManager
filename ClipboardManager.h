#pragma once
#define UNICODE
#define _UNICODE
#define WINVER 0x0601
#define _WIN32_WINNT 0x0601
#include <windows.h>
#include <string>
#include <vector>
#include <ctime>
using namespace std;

// 剪贴板内容类型
enum ClipType
{
    CLIP_TEXT = 0,   // 文字
    CLIP_IMAGE = 1   // 图片
};

// 历史记录结构
struct ClipRecord
{
    int id = 0;                  // 唯一标识
    ClipType type = CLIP_TEXT;   // 内容类型
    wstring content;             // 文字内容
    wstring preview;             // 预览文本
    wstring filePath;            // 文件路径（图片）
    long long timestampMs = 0;   // 毫秒时间戳
    bool isPinned = false;       // 是否置顶
    wstring dedupKey;            // 去重键（不入库）
};

// 剪贴板解析器（无状态，数据由桥接层持有）
class ClipboardManager
{
public:
    ClipboardManager ();
    ~ClipboardManager ();

    // 初始化剪贴板监听
    bool Initialize (HWND hWnd);

    // 设置数据目录
    void SetDataDir (const wstring& dataDir);

    // 捕获一条新记录（不含ID）
    bool CaptureNewRecord (ClipRecord& outRecord);

    // 复制内容到剪贴板
    bool CopyToClipboard (const wstring& content);

    // 初始化GDI+
    void InitializeGdiplus ();

    // 清理GDI+
    void ShutdownGdiplus ();

private:
    // 解析文字记录
    bool ParseText (ClipRecord& outRecord);

    // 解析图片记录
    bool ParseImage (ClipRecord& outRecord);

    // 带重试地打开剪贴板
    bool OpenClipboardWithRetry ();

    HWND m_hWnd;              // 窗口句柄
    wstring m_dataDir;        // 数据目录
    ULONG_PTR m_gdiplusToken; // GDI+令牌
    int m_imageSeq;           // 图片文件序号
};
