#define UNICODE
#define _UNICODE
#define WINVER 0x0601
#define _WIN32_WINNT 0x0601
#include "ClipboardManager.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <GdiPlus.h>
#include <chrono>
#include "RecordUtils.h"
#include "Logger.h"
using namespace std;

// PNG编码器缓存
static CLSID G_PngClsid;
static bool G_PngEncoderReady = false;

// 获取PNG编码器CLSID（进程内缓存）
static bool GetPngClsid (CLSID& clsid)
{
    if ( G_PngEncoderReady )
    {
        clsid = G_PngClsid;
        return true;
    }
    UINT num = 0;
    UINT size = 0;
    Gdiplus::GetImageEncodersSize (&num, &size);
    if ( size == 0 )
    {
        return false;
    }
    vector<BYTE> buffer (size);
    Gdiplus::ImageCodecInfo* pInfo = (Gdiplus::ImageCodecInfo*)buffer.data ();
    Gdiplus::GetImageEncoders (num, size, pInfo);
    for ( UINT i = 0; i < num; ++i )
    {
        if ( wcscmp (pInfo[i].MimeType, L"image/png") == 0 )
        {
            G_PngClsid = pInfo[i].Clsid;
            G_PngEncoderReady = true;
            clsid = G_PngClsid;
            return true;
        }
    }
    return false;
}

// 获取当前毫秒时间戳
static long long NowMs ()
{
    auto now = chrono::system_clock::now ();
    return (long long)chrono::duration_cast<chrono::milliseconds> (
        now.time_since_epoch ()).count ();
}

// 构造函数
ClipboardManager::ClipboardManager ()
    : m_hWnd (NULL), m_gdiplusToken (0), m_imageSeq (0)
{
}

// 析构函数
ClipboardManager::~ClipboardManager ()
{
}

// 初始化剪贴板监听
bool ClipboardManager::Initialize (HWND hWnd)
{
    m_hWnd = hWnd;
    if ( !AddClipboardFormatListener (m_hWnd) )
    {
        LogMessage ("AddClipboardFormatListener failed: %lu", GetLastError ());
        return false;
    }
    return true;
}

// 设置数据目录
void ClipboardManager::SetDataDir (const wstring& dataDir)
{
    m_dataDir = dataDir;
}

// 初始化GDI+
void ClipboardManager::InitializeGdiplus ()
{
    Gdiplus::GdiplusStartupInput gdiplusStartupInput;
    Gdiplus::GdiplusStartup (&m_gdiplusToken, &gdiplusStartupInput, NULL);
}

// 清理GDI+
void ClipboardManager::ShutdownGdiplus ()
{
    if ( m_gdiplusToken != 0 )
    {
        Gdiplus::GdiplusShutdown (m_gdiplusToken);
        m_gdiplusToken = 0;
    }
}

// 带重试地打开剪贴板
bool ClipboardManager::OpenClipboardWithRetry ()
{
    for ( int i = 0; i < 5; i++ )
    {
        if ( OpenClipboard (m_hWnd) )
        {
            return true;
        }
        Sleep ( 20 );
    }
    LogMessage ("OpenClipboard failed after retries");
    return false;
}

// 捕获一条新记录（不含ID）
bool ClipboardManager::CaptureNewRecord (ClipRecord& outRecord)
{
    outRecord = ClipRecord ();
    if ( IsClipboardFormatAvailable (CF_DIB) )
    {
        return ParseImage (outRecord);
    }
    if ( IsClipboardFormatAvailable (CF_UNICODETEXT) )
    {
        return ParseText (outRecord);
    }
    return false;
}

// 解析文字记录
bool ClipboardManager::ParseText (ClipRecord& outRecord)
{
    if ( !OpenClipboardWithRetry () )
    {
        return false;
    }
    HANDLE hData = GetClipboardData (CF_UNICODETEXT);
    if ( hData == NULL )
    {
        CloseClipboard ();
        return false;
    }
    wchar_t* pText = (wchar_t*)GlobalLock (hData);
    if ( pText == NULL )
    {
        CloseClipboard ();
        return false;
    }
    int length = (int)wcslen (pText);
    if ( length > 10000 )
    {
        length = 10000;
    }
    wstring content (pText, length);
    GlobalUnlock (hData);
    CloseClipboard ();

    if ( !IsValidContent (content) )
    {
        return false;
    }
    outRecord.type = CLIP_TEXT;
    outRecord.content = content;
    outRecord.preview = MakePreviewText (content);
    outRecord.timestampMs = NowMs ();
    outRecord.dedupKey = L"T:" + content;
    return true;
}

// 解析图片记录
bool ClipboardManager::ParseImage (ClipRecord& outRecord)
{
    if ( !OpenClipboardWithRetry () )
    {
        return false;
    }
    HANDLE hData = GetClipboardData (CF_DIB);
    if ( hData == NULL )
    {
        CloseClipboard ();
        return false;
    }
    void* pData = GlobalLock (hData);
    if ( pData == NULL )
    {
        CloseClipboard ();
        return false;
    }
    size_t dibSize = GlobalSize (hData);
    vector<BYTE> dibCopy ((BYTE*)pData, (BYTE*)pData + dibSize);
    GlobalUnlock (hData);
    CloseClipboard ();

    if ( dibSize < sizeof (BITMAPINFOHEADER) )
    {
        return false;
    }
    BITMAPINFOHEADER header = *(BITMAPINFOHEADER*)dibCopy.data ();
    size_t bitsOffset = ComputeDibBitsOffset (header);
    if ( bitsOffset >= dibSize )
    {
        LogMessage ("DIB bits offset out of range");
        return false;
    }
    int width = header.biWidth;
    int height = header.biHeight < 0 ? -header.biHeight : header.biHeight;
    unsigned long long checksum = ComputeImageChecksum (
        dibCopy.data () + bitsOffset, dibSize - bitsOffset, width, height);
    outRecord.dedupKey = MakeImageDedupKey (width, height, checksum);

    // 解码并保存PNG
    Gdiplus::Bitmap* pBitmap = DecodeDibToBitmap (dibCopy.data (), dibSize);
    if ( pBitmap == NULL )
    {
        LogMessage ("DecodeDibToBitmap failed");
        return false;
    }
    wstring clipsDir = m_dataDir + L"\\clips";
    wstring imagesDir = clipsDir + L"\\images";
    CreateDirectoryW (clipsDir.c_str (), NULL);
    CreateDirectoryW (imagesDir.c_str (), NULL);

    wstring filePath = imagesDir + L"\\img_" + to_wstring (NowMs ())
        + L"_" + to_wstring (GetCurrentProcessId ())
        + L"_" + to_wstring (++m_imageSeq) + L".png";
    CLSID pngClsid;
    if ( !GetPngClsid (pngClsid) )
    {
        delete pBitmap;
        LogMessage ("PNG encoder not found");
        return false;
    }
    Gdiplus::Status status = pBitmap->Save (filePath.c_str (), &pngClsid, NULL);
    delete pBitmap;
    if ( status != Gdiplus::Ok )
    {
        LogMessage ("PNG save failed: %d", (int)status);
        return false;
    }

    outRecord.type = CLIP_IMAGE;
    outRecord.content = L"[图片]";
    outRecord.preview = L"[图片]";
    outRecord.filePath = filePath;
    outRecord.timestampMs = NowMs ();
    return true;
}

// 复制内容到剪贴板
bool ClipboardManager::CopyToClipboard (const wstring& content)
{
    if ( content.empty () )
    {
        return false;
    }
    if ( !OpenClipboardWithRetry () )
    {
        return false;
    }
    EmptyClipboard ();
    HGLOBAL hMem = GlobalAlloc (GMEM_MOVEABLE, ( content.length () + 1 ) * sizeof (wchar_t));
    if ( hMem == NULL )
    {
        CloseClipboard ();
        return false;
    }
    wchar_t* pMem = (wchar_t*)GlobalLock (hMem);
    wcscpy_s (pMem, content.length () + 1, content.c_str ());
    GlobalUnlock (hMem);
    SetClipboardData (CF_UNICODETEXT, hMem);
    CloseClipboard ();
    return true;
}
