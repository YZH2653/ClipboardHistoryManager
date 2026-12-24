#define UNICODE
#define _UNICODE
#define WINVER 0x0601
#define _WIN32_WINNT 0x0601
#include <windows.h>
#include "Logger.h"
#include <cstdarg>
#include <cstdio>
#include <ctime>
using namespace std;

static wstring G_LogPath = L"";
static wstring G_LogDir = L"";
static const long G_LogMaxBytes = 512 * 1024;
static SRWLOCK G_LogLock = SRWLOCK_INIT;

// 滚动日志文件
static void RollLogFile ()
{
    WIN32_FILE_ATTRIBUTE_DATA info;
    if ( !GetFileAttributesExW (G_LogPath.c_str (), GetFileExInfoStandard, &info) )
    {
        return;
    }
    long long size = ( (long long)info.nFileSizeHigh << 32 ) + info.nFileSizeLow;
    if ( size < G_LogMaxBytes )
    {
        return;
    }
    wstring path3 = G_LogDir + L"\\app.log.3";
    wstring path2 = G_LogDir + L"\\app.log.2";
    wstring path1 = G_LogDir + L"\\app.log.1";
    DeleteFileW (path3.c_str ());
    MoveFileW (path2.c_str (), path3.c_str ());
    MoveFileW (path1.c_str (), path2.c_str ());
    MoveFileW (G_LogPath.c_str (), path1.c_str ());
}

// 初始化日志（含滚动）
void LogInit (const wstring& logDir)
{
    G_LogDir = logDir;
    CreateDirectoryW (logDir.c_str (), NULL);
    G_LogPath = logDir + L"\\app.log";
    RollLogFile ();
}

// 写入日志（printf风格）
void LogMessage (const char* fmt, ...)
{
    if ( G_LogPath.empty () )
    {
        return;
    }
    char message[2048];
    va_list args;
    va_start (args, fmt);
    vsnprintf (message, sizeof (message), fmt, args);
    va_end (args);

    time_t now = time (NULL);
    struct tm localCopy;
    struct tm* pLocal = localtime (&now);
    if ( pLocal != NULL )
    {
        localCopy = *pLocal;
    }
    else
    {
        memset (&localCopy, 0, sizeof (localCopy));
    }
    char stamp[32];
    strftime (stamp, sizeof (stamp), "%Y-%m-%d %H:%M:%S", &localCopy);

    // 加锁防多线程写坏日志
    AcquireSRWLockExclusive (&G_LogLock);
    RollLogFile ();
    FILE* file = _wfopen (G_LogPath.c_str (), L"a");
    if ( file != NULL )
    {
        fprintf (file, "[%s] %s\n", stamp, message);
        fclose (file);
    }
    ReleaseSRWLockExclusive (&G_LogLock);
}
