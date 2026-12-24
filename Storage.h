#pragma once
#define UNICODE
#define _UNICODE
#define WINVER 0x0601
#define _WIN32_WINNT 0x0601
#include <windows.h>
#include <string>
#include <vector>
#include "ClipboardManager.h"
using namespace std;

// 清理规则类型枚举
enum CleanupRuleType
{
    RULE_BY_TIME = 1,      // 按时间清理
    RULE_BY_COUNT = 2,     // 按数量清理
    RULE_BY_SIZE = 3       // 按大小清理
};

// 清理规则结构
struct CleanupRule
{
    int id;                    // 规则ID
    wstring name;              // 规则名称
    bool enabled;              // 是否启用
    int priority;              // 优先级
    CleanupRuleType type;      // 规则类型
    int days;                  // 保留天数
    int maxRecords;            // 最大记录数
    int maxSizeMB;             // 最大大小MB
    bool deleteImages;         // 是否删除图片
};

// 清理规则管理器类
class CleanupRuleManager
{
public:
    CleanupRuleManager ();
    ~CleanupRuleManager ();

    // 设置数据目录
    void SetRootDir (const wstring& rootDir);

    // 加载规则
    bool LoadRules ();

    // 保存规则
    bool SaveRules ();

    // 添加规则
    bool AddRule (CleanupRule rule);

    // 删除规则
    bool DeleteRule (int ruleId);

    // 更新规则
    bool UpdateRule (CleanupRule rule);

    // 上移规则
    bool MoveRuleUp (int ruleId);

    // 下移规则
    bool MoveRuleDown (int ruleId);

    // 获取所有规则
    vector<CleanupRule> GetRules ();

    // 预览清理效果
    vector<ClipRecord> PreviewCleanup (const vector<ClipRecord>& records);

    // 执行清理
    int ExecuteCleanup (vector<ClipRecord>& records);

private:
    // 获取规则配置文件路径
    wstring GetRulesPath ();

    // 生成下一个规则ID
    int GenerateRuleId ();

    vector<CleanupRule> m_rules;    // 清理规则列表
    wstring m_rootDir;              // 数据目录
    int m_nextId;                   // 下一个规则ID
};

// 存储管理器类
class Storage
{
public:
    Storage ();
    ~Storage ();

    // 设置exe目录（迁移旧数据用）
    void SetExeDir (const wstring& exeDir);

    // 初始化存储系统
    bool Initialize ();

    // 获取数据目录
    wstring GetDataDir ();

    // 插入单条记录
    bool InsertRecord (const ClipRecord& record);

    // 更新置顶状态
    bool UpdateRecordPin (int id, bool isPinned);

    // 删除单条记录
    bool DeleteRecordById (int id);

    // 批量删除记录
    int DeleteRecordsByIds (const vector<int>& ids);

    // 清空所有记录行
    bool ClearAllRows ();

    // 从数据库加载记录
    bool LoadRecords (vector<ClipRecord>& records);

    // 删除过期记录（含数据库与文件）
    int DeleteExpiredRecords (vector<ClipRecord>& records, int retentionDays);

    // 删除记录对应的图片文件
    void DeleteRecordFile (const ClipRecord& record);

    // 保存设置
    bool SaveSettings (int retentionDays, int maxRecords);

    // 加载设置
    bool LoadSettings (int& retentionDays, int& maxRecords);

    // 保存开机自启设置
    bool SaveAutoStartSetting (bool enabled);

    // 加载开机自启设置
    bool LoadAutoStartSetting (bool& enabled);

    // 保存最小化到托盘设置
    bool SaveMinimizeToTraySetting (bool enabled);

    // 加载最小化到托盘设置
    bool LoadMinimizeToTraySetting (bool& enabled);

    // 设置开机自启（写入/删除注册表）
    static bool SetAutoStart (bool enabled);

    // 检查是否已设置开机自启
    static bool IsAutoStartEnabled ();

    // 获取清理规则管理器
    CleanupRuleManager& GetCleanupRuleManager ();

private:
    // 解析用户数据目录
    void ResolveDataDir ();

    // 确保存储目录存在
    bool EnsureDirectories ();

    // 打开数据库并执行迁移
    bool OpenDatabase ();

    // 执行SQL（失败记日志）
    bool ExecSql (const char* sql);

    // 执行schema迁移
    bool MigrateSchema ();

    // 确保dedupKey列存在
    bool EnsureDedupKeyColumn ();

    // 修正迁移后图片路径
    bool FixImagePaths (const wstring& oldPrefix, const wstring& newPrefix);

    wstring m_exeDir;          // exe目录
    wstring m_dataDir;         // 数据目录
    bool m_initialized;        // 是否已初始化
    bool m_didMigrate;         // 本次是否迁移了数据
    wstring m_migrateOldClips; // 迁移源目录
    wstring m_migrateNewClips; // 迁移目标目录
    CleanupRuleManager m_cleanupRuleManager;  // 清理规则管理器
};

// 宽字符串转UTF-8
string wstring_to_utf8 (const wstring& wstr);

// UTF-8转宽字符串
wstring utf8_to_wstring (const string& str);

// 宽字符串转窄字符串（用于文件操作）
string wstring_to_string (const wstring& wstr);
