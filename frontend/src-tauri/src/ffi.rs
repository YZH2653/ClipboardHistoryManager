// FFI 绑定：Rust 调用 C++ 后端
use std::ffi::{CStr, CString};
use std::os::raw::c_char;


// C 兼容瘦身记录结构
#[repr(C)]
#[derive(Clone, Copy)]
pub struct FFISlimRecord {
    pub id: i64,
    pub record_type: i32,
    pub preview: [u8; 401],
    pub timestamp_ms: i64,
    pub is_pinned: bool,
}

// C 兼容设置结构
#[repr(C)]
pub struct FFISettings {
    pub retention_days: i32,
    pub max_records: i32,
    pub auto_start: bool,
    pub minimize_to_tray: bool,
}

// 外部 C 函数声明
extern "C" {
    fn FfiInitialize(root_dir_utf8: *const c_char) -> bool;
    fn FfiShutdown();
    fn FfiGetRevision() -> i64;
    fn FfiGetRecords(out_records: *mut FFISlimRecord, max_count: i32) -> i32;
    fn FfiSearchRecords(
        keyword_utf8: *const c_char,
        out_records: *mut FFISlimRecord,
        max_count: i32,
    ) -> i32;
    fn FfiGetRecordContent(id: i64) -> *mut c_char;
    fn FfiFreeString(ptr: *mut c_char);
    fn FfiDeleteRecord(id: i64) -> bool;
    fn FfiTogglePin(id: i64) -> bool;
    fn FfiBatchDelete(ids: *const i64, count: i32) -> i32;
    fn FfiClearAll();
    fn FfiGetSettings(settings: *mut FFISettings);
    fn FfiSaveSettings(settings: *const FFISettings);
    fn FfiWinVHelperMain() -> i32;
    fn FfiWinVTakeoverEnable() -> bool;
    fn FfiWinVTakeoverDisable() -> bool;
    fn FfiWinVTakeoverActive() -> bool;
    fn FfiSetWinVCallback(callback: extern "C" fn());
}

// 提权辅助进程入口（--winv-helper模式）
pub fn winv_helper_main() {
    unsafe { FfiWinVHelperMain(); }
}

// 开启Win+V接管
pub fn winv_takeover_enable() -> bool {
    unsafe { FfiWinVTakeoverEnable() }
}

// 关闭Win+V接管
pub fn winv_takeover_disable() -> bool {
    unsafe { FfiWinVTakeoverDisable() }
}

// 查询接管状态
pub fn winv_takeover_active() -> bool {
    unsafe { FfiWinVTakeoverActive() }
}

// 注册Win+V显示回调
pub fn set_winv_callback(callback: extern "C" fn()) {
    unsafe { FfiSetWinVCallback(callback); }
}

fn make_buffer() -> Vec<FFISlimRecord> {
    vec![
        FFISlimRecord {
            id: 0,
            record_type: 0,
            preview: [0u8; 401],
            timestamp_ms: 0,
            is_pinned: false,
        };
        10000
    ]
}

fn slim_to_record(r: &FFISlimRecord) -> crate::commands::ClipRecord {
    let preview = CStr::from_bytes_until_nul(&r.preview)
        .unwrap_or_default()
        .to_string_lossy()
        .to_string();
    crate::commands::ClipRecord {
        id: r.id,
        record_type: if r.record_type == 0 {
            "text"
        } else {
            "image"
        }
        .to_string(),
        preview,
        timestamp: chrono::DateTime::from_timestamp_millis(r.timestamp_ms)
            .unwrap_or_else(|| chrono::Utc::now())
            .to_rfc3339(),
        is_pinned: r.is_pinned,
    }
}

// 初始化
pub fn initialize(root_dir: &str) -> bool {
    let c_str = CString::new(root_dir).unwrap_or_default();
    unsafe { FfiInitialize(c_str.as_ptr()) }
}

// 关闭
pub fn shutdown() {
    unsafe { FfiShutdown(); }
}

// 获取修订号
pub fn get_revision() -> i64 {
    unsafe { FfiGetRevision() }
}

// 获取所有记录
pub fn get_records() -> Vec<crate::commands::ClipRecord> {
    let mut buffer = make_buffer();
    let count = unsafe { FfiGetRecords(buffer.as_mut_ptr(), 10000) };
    buffer[..count as usize]
        .iter()
        .map(slim_to_record)
        .collect()
}

// 按关键字搜索记录
pub fn search_records(keyword: &str) -> Vec<crate::commands::ClipRecord> {
    let c_str = CString::new(keyword).unwrap_or_default();
    let mut buffer = make_buffer();
    let count = unsafe { FfiSearchRecords(c_str.as_ptr(), buffer.as_mut_ptr(), 10000) };
    buffer[..count as usize]
        .iter()
        .map(slim_to_record)
        .collect()
}

// 获取记录正文
pub fn get_record_content(id: i64) -> Option<String> {
    unsafe {
        let ptr = FfiGetRecordContent(id);
        if ptr.is_null() {
            return None;
        }
        let content = CStr::from_ptr(ptr).to_string_lossy().to_string();
        FfiFreeString(ptr);
        Some(content)
    }
}

// 删除记录
pub fn delete_record(id: i64) -> bool {
    unsafe { FfiDeleteRecord(id) }
}

// 切换置顶
pub fn toggle_pin(id: i64) -> bool {
    unsafe { FfiTogglePin(id) }
}

// 批量删除
pub fn batch_delete(ids: &[i64]) -> i32 {
    unsafe { FfiBatchDelete(ids.as_ptr(), ids.len() as i32) }
}

// 清空所有
pub fn clear_all() {
    unsafe { FfiClearAll(); }
}

// 获取设置
pub fn get_settings() -> crate::commands::Settings {
    let mut ffi_settings = FFISettings {
        retention_days: 3,
        max_records: 1000,
        auto_start: false,
        minimize_to_tray: true,
    };
    unsafe { FfiGetSettings(&mut ffi_settings); }
    crate::commands::Settings {
        retention_days: ffi_settings.retention_days as i64,
        max_records: ffi_settings.max_records as i64,
        auto_start: ffi_settings.auto_start,
        minimize_to_tray: ffi_settings.minimize_to_tray,
    }
}

// 保存设置
pub fn save_settings(settings: &crate::commands::Settings) {
    let ffi_settings = FFISettings {
        retention_days: settings.retention_days as i32,
        max_records: settings.max_records as i32,
        auto_start: settings.auto_start,
        minimize_to_tray: settings.minimize_to_tray,
    };
    unsafe { FfiSaveSettings(&ffi_settings); }
}
