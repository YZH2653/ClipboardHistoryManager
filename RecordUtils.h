#pragma once
#define UNICODE
#define _UNICODE
#define WINVER 0x0601
#define _WIN32_WINNT 0x0601
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <string>
#include <vector>
#include "ClipboardManager.h"
using namespace std;

// 计算下一个可用ID
int ComputeNextId (const vector<ClipRecord>& records);

// 清理超限记录，返回被移除项
vector<ClipRecord> CleanupRecords (vector<ClipRecord>& records, int maxRecords);

// UTF-8按字节截断到码点边界
string TruncateUtf8Bytes (const string& text, size_t maxBytes);

// 校验内容合法性
bool IsValidContent (const wstring& content);

// 生成预览文本（前100字符）
wstring MakePreviewText (const wstring& content);

// 计算DIB位数据偏移
size_t ComputeDibBitsOffset (const BITMAPINFOHEADER& header);

// 解码DIB到位图（失败返回NULL）
Gdiplus::Bitmap* DecodeDibToBitmap (const void* dibData, size_t dibSize);

// 计算图像校验和
unsigned long long ComputeImageChecksum (
    const BYTE* pixels, size_t byteCount, int width, int height);

// 生成图像去重键
wstring MakeImageDedupKey (
    int width, int height, unsigned long long checksum);
