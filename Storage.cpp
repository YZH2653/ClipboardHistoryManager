#define UNICODE
#define _UNICODE
#define WINVER 0x0601
#define _WIN32_WINNT 0x0601
#include "Storage.h"
#include <windows.h>
#include <string>
#include <vector>
#include <fstream>
#include "sqlite3.h"
#include "json.hpp"
#include "Logger.h"
using namespace std;
using json = nlohmann::json;

static sqlite3* G_Db = NULL;

// 递归复制目录
static bool CopyDirRecursive (const wstring& src, const wstring& dst)
{
    CreateDirectoryW (dst.c_str (), NULL);
    WIN32_FIND_DATAW fd;
    HANDLE hFind = FindFirstFileW (( src + L"\\*" ).c_str (), &fd);
    if ( hFind == INVALID_HANDLE_VALUE )
    {
        return false;
    }
    do
    {
        wstring name = fd.cFileName;
        if ( name == L"." || name == L".." )
        {
            continue;
        }
        wstring srcPath = src + L"\\" + name;
        wstring dstPath = dst + L"\\" + name;
        if ( fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY )
        {
            if ( !CopyDirRecursive (srcPath, dstPath) )
            {
                FindClose (hFind);
                return false;
            }
        }
        else if ( !CopyFileW (srcPath.c_str (), dstPath.c_str (), FALSE) )
        {
            FindClose (hFind);
            return false;
        }
    } while ( FindNextFileW (hFind, &fd) );
    FindClose (hFind);
    return true;
}

// 递归删除目录
static void DeleteDirRecursive (const wstring& dir)
{
    WIN32_FIND_DATAW fd;
    HANDLE hFind = FindFirstFileW (( dir + L"\\*" ).c_str (), &fd);
    if ( hFind == INVALID_HANDLE_VALUE )
    {
        return;
    }
    do
    {
        wstring name = fd.cFileName;
        if ( name == L"." || name == L".." )
        {
            continue;
        }
        wstring path = dir + L"\\" + name;
        if ( fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY )
        {
            DeleteDirRecursive (path);
        }
        else
        {
            DeleteFileW (path.c_str ());
        }
    } while ( FindNextFileW (hFind, &fd) );
    FindClose (hFind);
    RemoveDirectoryW (dir.c_str ());
}

// 宽字符串转UTF-8
string wstring_to_utf8 (const wstring& wstr)
{
    if (wstr.empty ()) return string ();
    int size = WideCharToMultiByte (CP_UTF8, 0, wstr.c_str (), (int)wstr.length (), NULL, 0, NULL, NULL);
    string result (size, 0);
    WideCharToMultiByte (CP_UTF8, 0, wstr.c_str (), (int)wstr.length (), &result[0], size, NULL, NULL);
    return result;
}

// UTF-8转宽字符串
wstring utf8_to_wstring (const string& str)
{
    if (str.empty ()) return wstring ();
    int size = MultiByteToWideChar (CP_UTF8, 0, str.c_str (), (int)str.length (), NULL, 0);
    wstring result (size, 0);
    MultiByteToWideChar (CP_UTF8, 0, str.c_str (), (int)str.length (), &result[0], size);
    return result;
}

// 宽字符串转窄字符串（用于文件路径）
string wstring_to_string (const wstring& wstr)
{
    if (wstr.empty ()) return string ();
    int size = WideCharToMultiByte (CP_ACP, 0, wstr.c_str (), (int)wstr.length (), NULL, 0, NULL, NULL);
    string result (size, 0);
    WideCharToMultiByte (CP_ACP, 0, wstr.c_str (), (int)wstr.length (), &result[0], size, NULL, NULL);
    return result;
}

// 构造函数
Storage::Storage ()
    : m_initialized (false), m_didMigrate (false)
{
}

// 析构函数
Storage::~Storage ()
{
    if (G_Db)
    {
        sqlite3_close (G_Db);
        G_Db = NULL;
    }
}

// 设置exe目录（迁移旧数据用）
void Storage::SetExeDir (const wstring& exeDir)
{
    m_exeDir = exeDir;
    m_cleanupRuleManager.SetRootDir (exeDir);
}

// 获取数据目录
wstring Storage::GetDataDir ()
{
    return m_dataDir;
}

// 初始化存储系统
bool Storage::Initialize ()
{
    ResolveDataDir ();
    if ( !EnsureDirectories () )
    {
        return false;
    }
    m_cleanupRuleManager.SetRootDir (m_dataDir);
    if ( !OpenDatabase () )
    {
        return false;
    }
    if ( m_didMigrate )
    {
        // 图片路径指向旧位置，批量重写到新目录
        FixImagePaths (m_migrateOldClips, m_migrateNewClips);
    }
    m_cleanupRuleManager.LoadRules ();
    m_initialized = true;
    return true;
}

// 解析用户数据目录
void Storage::ResolveDataDir ()
{
    wchar_t appData[MAX_PATH];
    DWORD len = GetEnvironmentVariableW (L"LOCALAPPDATA", appData, MAX_PATH);
    wstring baseDir;
    if ( len > 0 && len < MAX_PATH )
    {
        baseDir = wstring (appData) + L"\\ClipboardHistoryManager";
    }
    // 数据固定放在 data 子目录，与安装的程序文件隔离
    wstring target = baseDir.empty () ? L"" : baseDir + L"\\data";
    // 迁移源按新旧优先：v2.1早期的base\clips、v2.0的exeDir\clips
    wstring legacyClips = baseDir + L"\\clips";
    wstring exeClips = m_exeDir + L"\\clips";
    bool useTarget = false;
    bool migrated = false;
    DWORD migrateError = 0;
    if ( !target.empty () )
    {
        CreateDirectoryW (baseDir.c_str (), NULL);
        CreateDirectoryW (target.c_str (), NULL);
        wstring newClips = target + L"\\clips";
        bool hasNew = GetFileAttributesW (newClips.c_str ()) != INVALID_FILE_ATTRIBUTES;
        wstring srcClips;
        if ( !hasNew && GetFileAttributesW (legacyClips.c_str ()) != INVALID_FILE_ATTRIBUTES )
        {
            srcClips = legacyClips;
        }
        else if ( !hasNew && GetFileAttributesW (exeClips.c_str ()) != INVALID_FILE_ATTRIBUTES )
        {
            srcClips = exeClips;
        }
        if ( !srcClips.empty () )
        {
            // 跨卷需复制后删除源（MoveFileW不能跨卷移目录）
            if ( CopyDirRecursive (srcClips, newClips) )
            {
                DeleteDirRecursive (srcClips);
                hasNew = true;
                migrated = true;
                m_didMigrate = true;
                m_migrateOldClips = srcClips;
                m_migrateNewClips = newClips;
            }
            else
            {
                migrateError = GetLastError ();
                if ( migrateError == 0 )
                {
                    migrateError = 1;
                }
                // 清理半成品目录，避免下次启动误用
                DeleteDirRecursive (newClips);
            }
        }
        useTarget = true;
        // 仅当迁移失败且旧数据仍在源位置时回退
        if ( migrateError != 0
            && GetFileAttributesW (srcClips.c_str ()) != INVALID_FILE_ATTRIBUTES )
        {
            useTarget = false;
        }
    }
    m_dataDir = useTarget ? target : m_exeDir;
    LogInit (m_dataDir + L"\\logs");
    if ( migrated )
    {
        LogMessage ("Clips migrated to user data dir");
    }
    if ( migrateError != 0 )
    {
        LogMessage ("Clips migrate failed: %lu", migrateError);
    }
    if ( !useTarget )
    {
        LogMessage ("Fallback to exe dir for data");
    }
}

// 确保存储目录存在
bool Storage::EnsureDirectories ()
{
    wstring clipsDir = m_dataDir + L"\\clips";
    wstring imagesDir = clipsDir + L"\\images";
    CreateDirectoryW (m_dataDir.c_str (), NULL);
    CreateDirectoryW (clipsDir.c_str (), NULL);
    CreateDirectoryW (imagesDir.c_str (), NULL);
    if ( GetFileAttributesW (clipsDir.c_str ()) == INVALID_FILE_ATTRIBUTES )
    {
        LogMessage ("Create clips dir failed: %lu", GetLastError ());
        return false;
    }
    return true;
}

// 执行SQL（失败记日志）
bool Storage::ExecSql (const char* sql)
{
    char* errMsg = NULL;
    int rc = sqlite3_exec (G_Db, sql, NULL, NULL, &errMsg);
    if ( rc )
    {
        LogMessage ("SQL failed [%s]: %s", sql, errMsg ? errMsg : "?");
        if ( errMsg ) sqlite3_free (errMsg);
        return false;
    }
    return true;
}

// 读取user_version回调
static int VersionCallback (void* data, int argc, char** argv, char** colNames)
{
    if ( argc > 0 && argv[0] )
    {
        *(int*)data = atoi (argv[0]);
    }
    return 0;
}

// 执行schema迁移
bool Storage::MigrateSchema ()
{
    int version = 0;
    sqlite3_exec (G_Db, "PRAGMA user_version;", VersionCallback, &version, NULL);
    if ( version < 2 )
    {
        // 任一步失败则回滚且不升版本，下次启动重试
        bool ok = ExecSql ("BEGIN;")
            && ExecSql ("UPDATE records SET timestamp = timestamp * 1000 "
                "WHERE timestamp > 0 AND timestamp < 1000000000000;")
            && ExecSql ("CREATE INDEX IF NOT EXISTS idx_records_timestamp "
                "ON records (timestamp DESC);")
            && ExecSql ("PRAGMA user_version = 2;")
            && ExecSql ("COMMIT;");
        if ( !ok )
        {
            ExecSql ("ROLLBACK;");
            LogMessage ("Schema migrate failed, will retry next launch");
            return false;
        }
        LogMessage ("Schema migrated to v2");
    }
    return EnsureDedupKeyColumn ();
}

// 读取列数回调
static int ColumnCountCallback (void* data, int argc, char** argv, char** colNames)
{
    (void)argc;
    (void)argv;
    (void)colNames;
    *(int*)data = *(int*)data + 1;
    return 0;
}

// 确保dedupKey列存在
bool Storage::EnsureDedupKeyColumn ()
{
    int count = 0;
    sqlite3_exec (G_Db, "SELECT 1 FROM pragma_table_info('records') "
        "WHERE name='dedupKey';", ColumnCountCallback, &count, NULL);
    if ( count > 0 )
    {
        return true;
    }
    return ExecSql ("ALTER TABLE records ADD COLUMN dedupKey TEXT DEFAULT '';");
}

// 修正迁移后图片路径
bool Storage::FixImagePaths (const wstring& oldPrefix, const wstring& newPrefix)
{
    if ( !G_Db ) return false;
    const char* sql = "UPDATE records SET filePath = REPLACE(filePath, ?, ?) "
        "WHERE filePath <> '' AND filePath IS NOT NULL;";
    sqlite3_stmt* stmt = NULL;
    if ( sqlite3_prepare_v2 (G_Db, sql, -1, &stmt, NULL) != SQLITE_OK )
    {
        LogMessage ("FixImagePaths prepare failed: %s", sqlite3_errmsg (G_Db));
        return false;
    }
    string oldUtf8 = wstring_to_utf8 (oldPrefix);
    string newUtf8 = wstring_to_utf8 (newPrefix);
    sqlite3_bind_text (stmt, 1, oldUtf8.c_str (), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text (stmt, 2, newUtf8.c_str (), -1, SQLITE_TRANSIENT);
    sqlite3_step (stmt);
    sqlite3_finalize (stmt);
    LogMessage ("Image paths remapped after migration");
    return true;
}

// 打开数据库并执行迁移
bool Storage::OpenDatabase ()
{
    string dbPath = wstring_to_utf8 (m_dataDir) + "\\clips\\history.db";
    int rc = sqlite3_open (dbPath.c_str (), &G_Db);
    if ( rc )
    {
        LogMessage ("sqlite3_open failed: %s", sqlite3_errmsg (G_Db));
        return false;
    }
    ExecSql ("PRAGMA journal_mode=WAL;");
    ExecSql ("PRAGMA synchronous=NORMAL;");
    ExecSql ("CREATE TABLE IF NOT EXISTS records ("
        "id INTEGER PRIMARY KEY,"
        "type INTEGER,"
        "content TEXT,"
        "preview TEXT,"
        "filePath TEXT,"
        "timestamp INTEGER,"
        "isPinned INTEGER,"
        "dedupKey TEXT DEFAULT ''"
        ");");
    ExecSql ("CREATE TABLE IF NOT EXISTS settings ("
        "key TEXT PRIMARY KEY,"
        "value INTEGER"
        ");");
    MigrateSchema ();
    return true;
}

// 插入单条记录
bool Storage::InsertRecord (const ClipRecord& record)
{
    if ( !G_Db ) return false;
    const char* sql = "INSERT INTO records "
        "(id, type, content, preview, filePath, timestamp, isPinned, dedupKey) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?);";
    sqlite3_stmt* stmt = NULL;
    int rc = sqlite3_prepare_v2 (G_Db, sql, -1, &stmt, NULL);
    if ( rc )
    {
        LogMessage ("InsertRecord prepare failed: %s", sqlite3_errmsg (G_Db));
        return false;
    }
    sqlite3_bind_int (stmt, 1, record.id);
    sqlite3_bind_int (stmt, 2, (int)record.type);
    string contentUtf8 = wstring_to_utf8 (record.content);
    string previewUtf8 = wstring_to_utf8 (record.preview);
    string pathUtf8 = wstring_to_utf8 (record.filePath);
    string dedupUtf8 = wstring_to_utf8 (record.dedupKey);
    sqlite3_bind_text (stmt, 3, contentUtf8.c_str (), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text (stmt, 4, previewUtf8.c_str (), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text (stmt, 5, pathUtf8.c_str (), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64 (stmt, 6, (sqlite3_int64)record.timestampMs);
    sqlite3_bind_int (stmt, 7, record.isPinned ? 1 : 0);
    sqlite3_bind_text (stmt, 8, dedupUtf8.c_str (), -1, SQLITE_TRANSIENT);
    rc = sqlite3_step (stmt);
    sqlite3_finalize (stmt);
    if ( rc != SQLITE_DONE )
    {
        LogMessage ("InsertRecord step failed: %s", sqlite3_errmsg (G_Db));
        return false;
    }
    return true;
}

// 更新置顶状态
bool Storage::UpdateRecordPin (int id, bool isPinned)
{
    if ( !G_Db ) return false;
    const char* sql = "UPDATE records SET isPinned = ? WHERE id = ?;";
    sqlite3_stmt* stmt = NULL;
    int rc = sqlite3_prepare_v2 (G_Db, sql, -1, &stmt, NULL);
    if ( rc )
    {
        LogMessage ("UpdateRecordPin prepare failed: %s", sqlite3_errmsg (G_Db));
        return false;
    }
    sqlite3_bind_int (stmt, 1, isPinned ? 1 : 0);
    sqlite3_bind_int (stmt, 2, id);
    rc = sqlite3_step (stmt);
    sqlite3_finalize (stmt);
    return rc == SQLITE_DONE;
}

// 删除单条记录
bool Storage::DeleteRecordById (int id)
{
    if ( !G_Db ) return false;
    const char* sql = "DELETE FROM records WHERE id = ?;";
    sqlite3_stmt* stmt = NULL;
    int rc = sqlite3_prepare_v2 (G_Db, sql, -1, &stmt, NULL);
    if ( rc )
    {
        LogMessage ("DeleteRecordById prepare failed: %s", sqlite3_errmsg (G_Db));
        return false;
    }
    sqlite3_bind_int (stmt, 1, id);
    rc = sqlite3_step (stmt);
    sqlite3_finalize (stmt);
    return rc == SQLITE_DONE;
}

// 批量删除记录
int Storage::DeleteRecordsByIds (const vector<int>& ids)
{
    if ( !G_Db ) return 0;
    ExecSql ("BEGIN;");
    const char* sql = "DELETE FROM records WHERE id = ?;";
    sqlite3_stmt* stmt = NULL;
    int deleted = 0;
    if ( sqlite3_prepare_v2 (G_Db, sql, -1, &stmt, NULL) == SQLITE_OK )
    {
        for ( int id : ids )
        {
            sqlite3_reset (stmt);
            sqlite3_clear_bindings (stmt);
            sqlite3_bind_int (stmt, 1, id);
            if ( sqlite3_step (stmt) == SQLITE_DONE )
            {
                deleted++;
            }
        }
        sqlite3_finalize (stmt);
        ExecSql ("COMMIT;");
    }
    else
    {
        LogMessage ("DeleteRecordsByIds prepare failed: %s", sqlite3_errmsg (G_Db));
        ExecSql ("ROLLBACK;");
    }
    return deleted;
}

// 清空所有记录行
bool Storage::ClearAllRows ()
{
    return ExecSql ("DELETE FROM records;");
}

// 从数据库加载记录
bool Storage::LoadRecords (vector<ClipRecord>& records)
{
    if ( !G_Db ) return false;
    const char* sql = "SELECT id, type, content, preview, filePath, timestamp, isPinned, dedupKey "
        "FROM records ORDER BY timestamp DESC;";
    sqlite3_stmt* stmt = NULL;
    int rc = sqlite3_prepare_v2 (G_Db, sql, -1, &stmt, NULL);
    if ( rc )
    {
        LogMessage ("LoadRecords prepare failed: %s", sqlite3_errmsg (G_Db));
        return false;
    }
    records.clear ();
    while ( sqlite3_step (stmt) == SQLITE_ROW )
    {
        ClipRecord record;
        record.id = sqlite3_column_int (stmt, 0);
        record.type = (ClipType)sqlite3_column_int (stmt, 1);
        const char* content = (const char*)sqlite3_column_text (stmt, 2);
        const char* preview = (const char*)sqlite3_column_text (stmt, 3);
        const char* filePath = (const char*)sqlite3_column_text (stmt, 4);
        record.content = content ? utf8_to_wstring (content) : L"";
        record.preview = preview ? utf8_to_wstring (preview) : L"";
        record.filePath = filePath ? utf8_to_wstring (filePath) : L"";
        record.timestampMs = (long long)sqlite3_column_int64 (stmt, 5);
        record.isPinned = sqlite3_column_int (stmt, 6) == 1;
        const char* dedupKey = (const char*)sqlite3_column_text (stmt, 7);
        record.dedupKey = dedupKey ? utf8_to_wstring (dedupKey) : L"";
        if ( record.dedupKey.empty () && record.type == CLIP_TEXT )
        {
            record.dedupKey = L"T:" + record.content;
        }
        records.push_back (record);
    }
    sqlite3_finalize (stmt);
    return true;
}

// 删除过期记录（含数据库与文件）
int Storage::DeleteExpiredRecords (vector<ClipRecord>& records, int retentionDays)
{
    if ( retentionDays <= 0 )
    {
        return 0;
    }
    long long nowMs = (long long)time (NULL) * 1000;
    long long expireMs = nowMs - ( (long long)retentionDays * 24 * 60 * 60 * 1000 );
    int deletedCount = 0;
    auto it = records.begin ();
    while ( it != records.end () )
    {
        if ( !it->isPinned && it->timestampMs < expireMs )
        {
            DeleteRecordFile (*it);
            DeleteRecordById (it->id);
            it = records.erase (it);
            deletedCount++;
        }
        else
        {
            ++it;
        }
    }
    return deletedCount;
}

// 删除记录对应的图片文件
void Storage::DeleteRecordFile (const ClipRecord& record)
{
    if ( record.type == CLIP_IMAGE && !record.filePath.empty () )
    {
        if ( !DeleteFileW (record.filePath.c_str ()) )
        {
            LogMessage ("Delete image file failed: %lu", GetLastError ());
        }
    }
}

// 保存设置
bool Storage::SaveSettings (int retentionDays, int maxRecords)
{
    if ( !G_Db ) return false;
    const char* sql = "INSERT OR REPLACE INTO settings (key, value) VALUES (?, ?);";
    sqlite3_stmt* stmt = NULL;
    int rc = sqlite3_prepare_v2 (G_Db, sql, -1, &stmt, NULL);
    if ( rc ) return false;
    sqlite3_reset (stmt);
    sqlite3_clear_bindings (stmt);
    sqlite3_bind_text (stmt, 1, "retentionDays", -1, SQLITE_STATIC);
    sqlite3_bind_int (stmt, 2, retentionDays);
    sqlite3_step (stmt);
    sqlite3_reset (stmt);
    sqlite3_clear_bindings (stmt);
    sqlite3_bind_text (stmt, 1, "maxRecords", -1, SQLITE_STATIC);
    sqlite3_bind_int (stmt, 2, maxRecords);
    sqlite3_step (stmt);
    sqlite3_finalize (stmt);
    return true;
}

// 加载设置
bool Storage::LoadSettings (int& retentionDays, int& maxRecords)
{
    retentionDays = 3;
    maxRecords = 1000;
    if ( !G_Db ) return true;
    const char* sql = "SELECT key, value FROM settings;";
    sqlite3_stmt* stmt = NULL;
    if ( sqlite3_prepare_v2 (G_Db, sql, -1, &stmt, NULL) != SQLITE_OK )
    {
        return true;
    }
    while ( sqlite3_step (stmt) == SQLITE_ROW )
    {
        const char* key = (const char*)sqlite3_column_text (stmt, 0);
        int value = sqlite3_column_int (stmt, 1);
        if ( key && string (key) == "retentionDays" )
        {
            retentionDays = value;
        }
        else if ( key && string (key) == "maxRecords" )
        {
            maxRecords = value;
        }
    }
    sqlite3_finalize (stmt);
    return true;
}

// 保存开机自启设置到数据库
bool Storage::SaveAutoStartSetting (bool enabled)
{
    if ( !G_Db ) return false;
    const char* sql = "INSERT OR REPLACE INTO settings (key, value) VALUES (?, ?);";
    sqlite3_stmt* stmt = NULL;
    if ( sqlite3_prepare_v2 (G_Db, sql, -1, &stmt, NULL) != SQLITE_OK ) return false;
    sqlite3_bind_text (stmt, 1, "autoStart", -1, SQLITE_STATIC);
    sqlite3_bind_int (stmt, 2, enabled ? 1 : 0);
    sqlite3_step (stmt);
    sqlite3_finalize (stmt);
    return true;
}

// 从数据库加载开机自启设置
bool Storage::LoadAutoStartSetting (bool& enabled)
{
    enabled = false;
    if ( !G_Db ) return true;
    const char* sql = "SELECT value FROM settings WHERE key = 'autoStart';";
    sqlite3_stmt* stmt = NULL;
    if ( sqlite3_prepare_v2 (G_Db, sql, -1, &stmt, NULL) != SQLITE_OK ) return true;
    if ( sqlite3_step (stmt) == SQLITE_ROW )
    {
        enabled = ( sqlite3_column_int (stmt, 0) == 1 );
    }
    sqlite3_finalize (stmt);
    return true;
}

// 保存最小化到托盘设置
bool Storage::SaveMinimizeToTraySetting (bool enabled)
{
    if ( !G_Db ) return false;
    const char* sql = "INSERT OR REPLACE INTO settings (key, value) VALUES (?, ?);";
    sqlite3_stmt* stmt = NULL;
    if ( sqlite3_prepare_v2 (G_Db, sql, -1, &stmt, NULL) != SQLITE_OK ) return false;
    sqlite3_bind_text (stmt, 1, "minimizeToTray", -1, SQLITE_STATIC);
    sqlite3_bind_int (stmt, 2, enabled ? 1 : 0);
    sqlite3_step (stmt);
    sqlite3_finalize (stmt);
    return true;
}

// 加载最小化到托盘设置
bool Storage::LoadMinimizeToTraySetting (bool& enabled)
{
    enabled = true;
    if ( !G_Db ) return true;
    const char* sql = "SELECT value FROM settings WHERE key = 'minimizeToTray';";
    sqlite3_stmt* stmt = NULL;
    if ( sqlite3_prepare_v2 (G_Db, sql, -1, &stmt, NULL) != SQLITE_OK ) return true;
    if ( sqlite3_step (stmt) == SQLITE_ROW )
    {
        enabled = ( sqlite3_column_int (stmt, 0) == 1 );
    }
    sqlite3_finalize (stmt);
    return true;
}

// 设置开机自启（写入/删除注册表）
bool Storage::SetAutoStart (bool enabled)
{
    HKEY hKey;
    LPCWSTR regPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    LONG result = RegOpenKeyExW (HKEY_CURRENT_USER, regPath, 0, KEY_SET_VALUE | KEY_QUERY_VALUE, &hKey);
    if ( result != ERROR_SUCCESS )
    {
        LogMessage ("RegOpenKeyEx failed: %ld", result);
        return false;
    }
    if ( enabled )
    {
        wchar_t exePath[MAX_PATH];
        GetModuleFileNameW (NULL, exePath, MAX_PATH);
        wstring cmdLine = L"\"" + wstring (exePath) + L"\" --minimized";
        result = RegSetValueExW (hKey, L"ClipboardHistoryManager", 0, REG_SZ,
            (const BYTE*)cmdLine.c_str (), (DWORD)( cmdLine.length () + 1 ) * sizeof (wchar_t));
    }
    else
    {
        result = RegDeleteValueW (hKey, L"ClipboardHistoryManager");
        if ( result == ERROR_FILE_NOT_FOUND )
        {
            result = ERROR_SUCCESS;
        }
    }
    RegCloseKey (hKey);
    return ( result == ERROR_SUCCESS );
}

// 检查是否已设置开机自启
bool Storage::IsAutoStartEnabled ()
{
    HKEY hKey;
    LPCWSTR regPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    LONG result = RegOpenKeyExW (HKEY_CURRENT_USER, regPath, 0, KEY_QUERY_VALUE, &hKey);
    if ( result != ERROR_SUCCESS )
    {
        return false;
    }
    wchar_t value[MAX_PATH];
    DWORD valueSize = sizeof (value);
    DWORD valueType = 0;
    result = RegQueryValueExW (hKey, L"ClipboardHistoryManager", NULL, &valueType,
        (LPBYTE)value, &valueSize);
    RegCloseKey (hKey);
    return ( result == ERROR_SUCCESS );
}

// 获取清理规则管理器
CleanupRuleManager& Storage::GetCleanupRuleManager ()
{
    return m_cleanupRuleManager;
}

// CleanupRuleManager 实现

// 构造函数
CleanupRuleManager::CleanupRuleManager ()
    : m_nextId (1)
{
}

// 析构函数
CleanupRuleManager::~CleanupRuleManager ()
{
}

// 设置数据目录
void CleanupRuleManager::SetRootDir (const wstring& rootDir)
{
    m_rootDir = rootDir;
}

// 获取规则配置文件路径
wstring CleanupRuleManager::GetRulesPath ()
{
    return m_rootDir + L"\\clips\\cleanup_rules.json";
}

// 生成下一个规则ID
int CleanupRuleManager::GenerateRuleId ()
{
    return m_nextId++;
}

// 加载规则
bool CleanupRuleManager::LoadRules ()
{
    wstring path = GetRulesPath ();
    ifstream file (path.c_str ());
    if (!file.is_open ())
    {
        m_rules.clear ();
        m_nextId = 1;
        return true;
    }
    try
    {
        json j;
        file >> j;
        file.close ();
        m_rules.clear ();
        m_nextId = 1;
        if ( j.contains ("rules") && j["rules"].is_array () )
        {
            for ( const auto& ruleJson : j["rules"] )
            {
                CleanupRule rule;
                rule.id = ruleJson.value ("id", 0);
                rule.name = utf8_to_wstring (ruleJson.value ("name", ""));
                rule.enabled = ruleJson.value ("enabled", true);
                rule.priority = ruleJson.value ("priority", 0);
                rule.type = (CleanupRuleType)ruleJson.value ("type", 1);
                rule.days = ruleJson.value ("days", 30);
                rule.maxRecords = ruleJson.value ("maxRecords", 1000);
                rule.maxSizeMB = ruleJson.value ("maxSizeMB", 100);
                rule.deleteImages = ruleJson.value ("deleteImages", true);
                m_rules.push_back (rule);
                if ( rule.id >= m_nextId )
                {
                    m_nextId = rule.id + 1;
                }
            }
        }
        if ( j.contains ("nextId") )
        {
            m_nextId = j["nextId"];
        }
        return true;
    }
    catch (...)
    {
        LogMessage ("LoadRules parse failed");
        return false;
    }
}

// 保存规则
bool CleanupRuleManager::SaveRules ()
{
    wstring path = GetRulesPath ();
    wstring dir = m_rootDir + L"\\clips";
    CreateDirectoryW (dir.c_str (), NULL);
    json j;
    j["nextId"] = m_nextId;
    json rulesArray = json::array ();
    for ( const auto& rule : m_rules )
    {
        json ruleJson;
        ruleJson["id"] = rule.id;
        ruleJson["name"] = wstring_to_utf8 (rule.name);
        ruleJson["enabled"] = rule.enabled;
        ruleJson["priority"] = rule.priority;
        ruleJson["type"] = (int)rule.type;
        ruleJson["days"] = rule.days;
        ruleJson["maxRecords"] = rule.maxRecords;
        ruleJson["maxSizeMB"] = rule.maxSizeMB;
        ruleJson["deleteImages"] = rule.deleteImages;
        rulesArray.push_back (ruleJson);
    }
    j["rules"] = rulesArray;
    ofstream file (path.c_str ());
    if (!file.is_open ())
    {
        return false;
    }
    file << j.dump (4);
    file.close ();
    return true;
}

// 添加规则
bool CleanupRuleManager::AddRule (CleanupRule rule)
{
    rule.id = GenerateRuleId ();
    rule.priority = (int)m_rules.size ();
    m_rules.push_back (rule);
    return SaveRules ();
}

// 删除规则
bool CleanupRuleManager::DeleteRule (int ruleId)
{
    for ( auto it = m_rules.begin (); it != m_rules.end (); ++it )
    {
        if ( it->id == ruleId )
        {
            m_rules.erase (it);
            for ( int i = 0; i < (int)m_rules.size (); i++ )
            {
                m_rules[i].priority = i;
            }
            return SaveRules ();
        }
    }
    return false;
}

// 更新规则
bool CleanupRuleManager::UpdateRule (CleanupRule rule)
{
    for ( auto& existingRule : m_rules )
    {
        if ( existingRule.id == rule.id )
        {
            existingRule.name = rule.name;
            existingRule.enabled = rule.enabled;
            existingRule.type = rule.type;
            existingRule.days = rule.days;
            existingRule.maxRecords = rule.maxRecords;
            existingRule.maxSizeMB = rule.maxSizeMB;
            existingRule.deleteImages = rule.deleteImages;
            return SaveRules ();
        }
    }
    return false;
}

// 上移规则
bool CleanupRuleManager::MoveRuleUp (int ruleId)
{
    for ( int i = 0; i < (int)m_rules.size (); i++ )
    {
        if ( m_rules[i].id == ruleId && i > 0 )
        {
            swap (m_rules[i], m_rules[i - 1]);
            m_rules[i].priority = i;
            m_rules[i - 1].priority = i - 1;
            return SaveRules ();
        }
    }
    return false;
}

// 下移规则
bool CleanupRuleManager::MoveRuleDown (int ruleId)
{
    for ( int i = 0; i < (int)m_rules.size (); i++ )
    {
        if ( m_rules[i].id == ruleId && i < (int)m_rules.size () - 1 )
        {
            swap (m_rules[i], m_rules[i + 1]);
            m_rules[i].priority = i;
            m_rules[i + 1].priority = i + 1;
            return SaveRules ();
        }
    }
    return false;
}

// 获取所有规则
vector<CleanupRule> CleanupRuleManager::GetRules ()
{
    return m_rules;
}

// 预览清理效果
vector<ClipRecord> CleanupRuleManager::PreviewCleanup (const vector<ClipRecord>& records)
{
    vector<ClipRecord> toDelete;
    vector<ClipRecord> remaining = records;
    vector<CleanupRule> sortedRules = m_rules;
    sort (sortedRules.begin (), sortedRules.end (), [] (const CleanupRule& a, const CleanupRule& b)
    {
        return a.priority < b.priority;
    });
    for ( const auto& rule : sortedRules )
    {
        if (!rule.enabled)
        {
            continue;
        }
        vector<ClipRecord> ruleRemaining;
        switch (rule.type)
        {
        case RULE_BY_TIME:
        {
            long long nowMs = (long long)time (NULL) * 1000;
            long long expireMs = nowMs - ( (long long)rule.days * 24 * 60 * 60 * 1000 );
            for ( const auto& record : remaining )
            {
                if (!record.isPinned && record.timestampMs < expireMs)
                {
                    toDelete.push_back (record);
                }
                else
                {
                    ruleRemaining.push_back (record);
                }
            }
            remaining = ruleRemaining;
            break;
        }
        case RULE_BY_COUNT:
        {
            if ((int)remaining.size () > rule.maxRecords)
            {
                sort (remaining.begin (), remaining.end (), [] (const ClipRecord& a, const ClipRecord& b)
                {
                    return a.timestampMs > b.timestampMs;
                });
                for ( int i = rule.maxRecords; i < (int)remaining.size (); i++ )
                {
                    if (!remaining[i].isPinned)
                    {
                        toDelete.push_back (remaining[i]);
                    }
                }
                if ((int)remaining.size () > rule.maxRecords)
                {
                    remaining.resize (rule.maxRecords);
                }
            }
            break;
        }
        case RULE_BY_SIZE:
        {
            long long totalSize = 0;
            for ( const auto& record : remaining )
            {
                if ( record.type == CLIP_IMAGE && !record.filePath.empty () )
                {
                    WIN32_FILE_ATTRIBUTE_DATA fileInfo;
                    if (GetFileAttributesExW (record.filePath.c_str (), GetFileExInfoStandard, &fileInfo))
                    {
                        totalSize += ((long long)fileInfo.nFileSizeHigh << 32) + fileInfo.nFileSizeLow;
                    }
                }
                else
                {
                    totalSize += record.content.length () * sizeof (wchar_t);
                }
            }
            long long maxSizeBytes = (long long)rule.maxSizeMB * 1024 * 1024;
            if (totalSize > maxSizeBytes)
            {
                sort (remaining.begin (), remaining.end (), [] (const ClipRecord& a, const ClipRecord& b)
                {
                    return a.timestampMs > b.timestampMs;
                });
                long long currentSize = 0;
                vector<ClipRecord> newRemaining;
                for ( const auto& record : remaining )
                {
                    long long recordSize = 0;
                    if ( record.type == CLIP_IMAGE && !record.filePath.empty () )
                    {
                        WIN32_FILE_ATTRIBUTE_DATA fileInfo;
                        if (GetFileAttributesExW (record.filePath.c_str (), GetFileExInfoStandard, &fileInfo))
                        {
                            recordSize = ((long long)fileInfo.nFileSizeHigh << 32) + fileInfo.nFileSizeLow;
                        }
                    }
                    else
                    {
                        recordSize = record.content.length () * sizeof (wchar_t);
                    }
                    if (currentSize + recordSize <= maxSizeBytes)
                    {
                        newRemaining.push_back (record);
                        currentSize += recordSize;
                    }
                    else if (!record.isPinned)
                    {
                        toDelete.push_back (record);
                    }
                }
                remaining = newRemaining;
            }
            break;
        }
        }
    }
    return toDelete;
}

// 执行清理
int CleanupRuleManager::ExecuteCleanup (vector<ClipRecord>& records)
{
    vector<ClipRecord> toDelete = PreviewCleanup (records);
    int deletedCount = 0;
    for ( const auto& deleteRecord : toDelete )
    {
        for ( auto it = records.begin (); it != records.end (); ++it )
        {
            if ( it->id == deleteRecord.id )
            {
                if ( it->type == CLIP_IMAGE && !it->filePath.empty () )
                {
                    DeleteFileW (it->filePath.c_str ());
                }
                records.erase (it);
                deletedCount++;
                break;
            }
        }
    }
    return deletedCount;
}
