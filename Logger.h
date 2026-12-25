#pragma once
#define UNICODE
#define _UNICODE
#include <string>
using namespace std;

// 初始化日志（含滚动）
void LogInit (const wstring& logDir);

// 写入日志（printf风格）
void LogMessage (const char* fmt, ...);
