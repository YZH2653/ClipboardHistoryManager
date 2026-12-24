#define UNICODE
#define _UNICODE
#define WINVER 0x0601
#define _WIN32_WINNT 0x0601
#include "RecordUtils.h"
#include <cstring>
#include <cstdio>
using namespace std;

// 计算下一个可用ID
int ComputeNextId (const vector<ClipRecord>& records)
{
    int maxId = 0;
    for ( const auto& record : records )
    {
        if ( record.id > maxId )
        {
            maxId = record.id;
        }
    }
    return maxId + 1;
}

// 清理超限记录，返回被移除项
vector<ClipRecord> CleanupRecords (vector<ClipRecord>& records, int maxRecords)
{
    vector<ClipRecord> removed;
    if ( maxRecords <= 0 )
    {
        return removed;
    }
    while ( (int)records.size () > maxRecords )
    {
        bool deleted = false;
        for ( auto it = records.rbegin (); it != records.rend (); ++it )
        {
            if ( !it->isPinned )
            {
                removed.push_back (*it);
                records.erase ( --( it.base () ) );
                deleted = true;
                break;
            }
        }
        if ( !deleted )
        {
            break;
        }
    }
    return removed;
}

// UTF-8按字节截断到码点边界
string TruncateUtf8Bytes (const string& text, size_t maxBytes)
{
    if ( text.size () <= maxBytes )
    {
        return text;
    }
    size_t cut = maxBytes;
    while ( cut > 0 )
    {
        unsigned char ch = (unsigned char)text[cut];
        if ( ( ch & 0xC0 ) != 0x80 )
        {
            break;
        }
        cut--;
    }
    return text.substr (0, cut);
}

// 校验内容合法性
bool IsValidContent (const wstring& content)
{
    if ( content.empty () )
    {
        return false;
    }
    bool allBlank = true;
    int nonPrintableCount = 0;
    for ( wchar_t ch : content )
    {
        if ( ch != L' ' && ch != L'\t' && ch != L'\n' && ch != L'\r' )
        {
            allBlank = false;
        }
        if ( ch < 32 && ch != L'\n' && ch != L'\r' && ch != L'\t' )
        {
            nonPrintableCount++;
        }
    }
    if ( allBlank )
    {
        return false;
    }
    if ( nonPrintableCount > (int)content.length () / 10 )
    {
        return false;
    }
    return true;
}

// 生成预览文本（前100字符）
wstring MakePreviewText (const wstring& content)
{
    int previewLen = (int)content.length ();
    if ( previewLen > 100 )
    {
        previewLen = 100;
    }
    wstring preview = content.substr (0, previewLen);
    if ( (int)content.length () > 100 )
    {
        preview += L"...";
    }
    return preview;
}

// 校验DIB头参数合法性
static bool IsDibHeaderValid (const BITMAPINFOHEADER& header)
{
    if ( header.biWidth <= 0 || header.biHeight == 0
        || header.biHeight == ( -2147483647 - 1 ) )
    {
        return false;
    }
    if ( header.biBitCount != 1 && header.biBitCount != 4
        && header.biBitCount != 8 && header.biBitCount != 16
        && header.biBitCount != 24 && header.biBitCount != 32 )
    {
        return false;
    }
    // 调色板数上限，防整数回绕
    if ( header.biClrUsed > 256 )
    {
        return false;
    }
    return true;
}

// 计算调色板/掩码字节数
static size_t ComputeDibPaletteBytes (const BITMAPINFOHEADER& header)
{
    if ( header.biBitCount <= 8 )
    {
        DWORD colors = header.biClrUsed ? header.biClrUsed : ( 1u << header.biBitCount );
        return (size_t)colors * 4;
    }
    return (size_t)header.biClrUsed * 4;
}

// 计算DIB位数据偏移（非法头返回SIZE_MAX）
size_t ComputeDibBitsOffset (const BITMAPINFOHEADER& header)
{
    if ( !IsDibHeaderValid (header) )
    {
        return (size_t)-1;
    }
    size_t offset = header.biSize;
    if ( header.biCompression == 3 && header.biSize == 40 )
    {
        offset += 12;
    }
    offset += ComputeDibPaletteBytes (header);
    return offset;
}

// 解码DIB到位图（失败返回NULL）
Gdiplus::Bitmap* DecodeDibToBitmap (const void* dibData, size_t dibSize)
{
    if ( dibData == NULL || dibSize < sizeof (BITMAPINFOHEADER) )
    {
        return NULL;
    }
    const BYTE* pBytes = (const BYTE*)dibData;
    BITMAPINFOHEADER norm = *(const BITMAPINFOHEADER*)dibData;
    if ( !IsDibHeaderValid (norm) )
    {
        return NULL;
    }
    bool topDown = norm.biHeight < 0;
    if ( topDown )
    {
        norm.biHeight = -norm.biHeight;
    }
    size_t bitsOffset = ComputeDibBitsOffset (norm);
    if ( bitsOffset >= dibSize )
    {
        return NULL;
    }
    const BYTE* pBits = pBytes + bitsOffset;
    // 构造规范化BITMAPINFO（40字节头+掩码+调色板）
    size_t masksSize = ( norm.biCompression == 3 ) ? 12 : 0;
    size_t palSize = ComputeDibPaletteBytes (norm);
    norm.biSize = sizeof (BITMAPINFOHEADER);
    vector<BYTE> buffer (sizeof (BITMAPINFOHEADER) + masksSize + palSize, 0);
    memcpy (buffer.data (), &norm, sizeof (BITMAPINFOHEADER));
    if ( masksSize > 0 )
    {
        memcpy (buffer.data () + sizeof (BITMAPINFOHEADER), pBytes + 40, 12);
    }
    if ( palSize > 0 )
    {
        memcpy (buffer.data () + sizeof (BITMAPINFOHEADER) + masksSize,
            pBytes + 40 + masksSize, palSize);
    }
    Gdiplus::Bitmap* pBitmap = Gdiplus::Bitmap::FromBITMAPINFO (
        (const BITMAPINFO*)buffer.data (), (void*)pBits);
    if ( pBitmap != NULL && topDown )
    {
        pBitmap->RotateFlip (Gdiplus::RotateNoneFlipY);
    }
    return pBitmap;
}

// 计算图像校验和
unsigned long long ComputeImageChecksum (
    const BYTE* pixels, size_t byteCount, int width, int height)
{
    unsigned long long hash = 1469598103934665603ULL;
    for ( size_t i = 0; i < byteCount; i++ )
    {
        hash ^= pixels[i];
        hash *= 1099511628211ULL;
    }
    for ( int shift = 0; shift < 32; shift += 8 )
    {
        hash ^= ( (unsigned long long)width >> shift ) & 0xFF;
        hash *= 1099511628211ULL;
        hash ^= ( (unsigned long long)height >> shift ) & 0xFF;
        hash *= 1099511628211ULL;
    }
    return hash;
}

// 生成图像去重键
wstring MakeImageDedupKey (
    int width, int height, unsigned long long checksum)
{
    wchar_t buf[80];
    swprintf (buf, 80, L"I:%dx%dx%llx", width, height, checksum);
    return wstring (buf);
}
