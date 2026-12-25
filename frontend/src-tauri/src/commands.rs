use serde::{Deserialize, Serialize};

// 剪贴板记录（瘦身）
#[derive(Debug, Serialize, Deserialize, Clone)]
pub struct ClipRecord {
    pub id: i64,
    #[serde(rename = "type")]
    pub record_type: String,
    pub preview: String,
    pub timestamp: String,
    #[serde(rename = "isPinned")]
    pub is_pinned: bool,
}

// 设置
#[derive(Debug, Serialize, Deserialize, Clone)]
pub struct Settings {
    #[serde(rename = "retentionDays")]
    pub retention_days: i64,
    #[serde(rename = "maxRecords")]
    pub max_records: i64,
    #[serde(rename = "autoStart")]
    pub auto_start: bool,
    #[serde(rename = "minimizeToTray")]
    pub minimize_to_tray: bool,
}

// 获取修订号（变化才需拉取列表）
#[tauri::command]
pub fn get_revision() -> Result<i64, String> {
    Ok(crate::ffi::get_revision())
}

// 获取所有记录
#[tauri::command]
pub fn get_records() -> Result<Vec<ClipRecord>, String> {
    Ok(crate::ffi::get_records())
}

// 按关键字搜索记录
#[tauri::command]
pub fn search_records(keyword: String) -> Result<Vec<ClipRecord>, String> {
    Ok(crate::ffi::search_records(&keyword))
}

// 获取记录内容（用于复制）
#[tauri::command]
pub fn get_record_content(id: i64) -> Result<String, String> {
    crate::ffi::get_record_content(id).ok_or_else(|| "记录不存在".to_string())
}

// 删除记录
#[tauri::command]
pub fn delete_record(id: i64) -> Result<(), String> {
    if crate::ffi::delete_record(id) {
        Ok(())
    } else {
        Err("删除失败".to_string())
    }
}

// 切换置顶
#[tauri::command]
pub fn toggle_pin(id: i64) -> Result<bool, String> {
    Ok(crate::ffi::toggle_pin(id))
}

// 批量删除
#[tauri::command]
pub fn batch_delete_records(ids: Vec<i64>) -> Result<(), String> {
    crate::ffi::batch_delete(&ids);
    Ok(())
}

// 获取设置
#[tauri::command]
pub fn get_settings() -> Result<Settings, String> {
    Ok(crate::ffi::get_settings())
}

// 保存设置
#[tauri::command]
pub fn save_settings(settings: Settings) -> Result<(), String> {
    crate::ffi::save_settings(&settings);
    Ok(())
}

// 清空所有记录
#[tauri::command]
pub fn clear_all_records() -> Result<(), String> {
    crate::ffi::clear_all();
    Ok(())
}

// 开启Win+V接管（请求管理员授权）
#[tauri::command]
pub fn winv_takeover_enable() -> Result<bool, String> {
    if crate::ffi::winv_takeover_enable() {
        Ok(true)
    } else {
        Err("开启失败：授权被取消或辅助进程未就绪".to_string())
    }
}

// 关闭Win+V接管
#[tauri::command]
pub fn winv_takeover_disable() -> Result<bool, String> {
    if crate::ffi::winv_takeover_disable() {
        Ok(true)
    } else {
        Err("关闭失败：辅助进程未响应".to_string())
    }
}

// 查询Win+V接管状态
#[tauri::command]
pub fn winv_takeover_active() -> Result<bool, String> {
    Ok(crate::ffi::winv_takeover_active())
}
