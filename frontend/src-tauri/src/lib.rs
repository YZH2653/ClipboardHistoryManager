mod commands;
mod ffi;

use tauri::Manager;
use tauri::menu::{MenuBuilder, MenuItemBuilder};
use tauri::tray::{TrayIconBuilder, TrayIconEvent};
use tauri_plugin_global_shortcut::{GlobalShortcutExt, ShortcutState};

// 主窗口句柄（供Win+V回调使用）
static APP_HANDLE: std::sync::Mutex<Option<tauri::AppHandle>> =
    std::sync::Mutex::new(None);

// Win+V被拦截时切换主窗口显示
extern "C" fn on_winv_show() {
    if let Ok(guard) = APP_HANDLE.lock() {
        if let Some(app) = guard.as_ref() {
            if let Some(window) = app.get_webview_window("main") {
                if window.is_visible().unwrap_or(false) {
                    let _ = window.hide();
                } else {
                    let _ = window.show();
                    let _ = window.set_focus();
                }
            }
        }
    }
}

// Win+V提权辅助进程入口（无界面，只跑键盘钩子）
pub fn run_winv_helper() {
    ffi::winv_helper_main();
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    tauri::Builder::default()
        .plugin(tauri_plugin_shell::init())
        .plugin(tauri_plugin_notification::init())
        .plugin(tauri_plugin_global_shortcut::Builder::new().build())
        .plugin(tauri_plugin_single_instance::init(|app, _args, _cwd| {
            if let Some(window) = app.get_webview_window("main") {
                let _ = window.show();
                let _ = window.set_focus();
            }
        }))
        .setup(|app| {
            // 获取exe目录，初始化C++后端
            let exe_path = std::env::current_exe().unwrap_or_default();
            let exe_dir = exe_path
                .parent()
                .unwrap_or(std::path::Path::new("."))
                .to_string_lossy()
                .to_string();

            if !ffi::initialize(&exe_dir) {
                eprintln!("C++后端初始化失败");
            }

            // 注册Win+V接管回调
            *APP_HANDLE.lock().unwrap() = Some(app.handle().clone());
            ffi::set_winv_callback(on_winv_show);

            // 创建托盘菜单
            let show_item = MenuItemBuilder::with_id("show", "显示窗口").build(app)?;
            let quit_item = MenuItemBuilder::with_id("quit", "退出").build(app)?;
            let menu = MenuBuilder::new(app)
                .item(&show_item)
                .item(&quit_item)
                .build()?;

            // 创建系统托盘图标
            let _tray = TrayIconBuilder::new()
                .icon(app.default_window_icon().unwrap().clone())
                .tooltip("历史剪贴板管理器")
                .menu(&menu)
                .on_menu_event(|app, event| match event.id().as_ref() {
                    "show" => {
                        if let Some(window) = app.get_webview_window("main") {
                            let _ = window.show();
                            let _ = window.set_focus();
                        }
                    }
                    "quit" => {
                        ffi::shutdown();
                        app.exit(0);
                    }
                    _ => {}
                })
                .on_tray_icon_event(|tray_icon, event| {
                    if let TrayIconEvent::DoubleClick { .. } = event {
                        let app = tray_icon.app_handle();
                        if let Some(window) = app.get_webview_window("main") {
                            let _ = window.show();
                            let _ = window.set_focus();
                        }
                    }
                })
                .build(app)?;

            // 拦截关闭事件，最小化到托盘
            let window = app.get_webview_window("main").unwrap();
            let window_clone = window.clone();
            window.on_window_event(move |event| {
                if let tauri::WindowEvent::CloseRequested { api, .. } = event {
                    api.prevent_close();
                    let _ = window_clone.hide();
                }
            });

            // 检测 --minimized 参数（开机自启时隐藏窗口）
            let args: Vec<String> = std::env::args().collect();
            if args.contains(&"--minimized".to_string()) {
                let _ = window.hide();
            }

            // 注册全局快捷键
            let app_handle = app.handle().clone();

            // Ctrl+Alt+V: 显示/隐藏窗口（只在按下时触发）
            let app_clone = app_handle.clone();
            let _ = app_handle.global_shortcut().on_shortcut(
                "CmdOrCtrl+Alt+V",
                move |_app, _shortcut, event| {
                    if event.state == ShortcutState::Pressed {
                        if let Some(window) = app_clone.get_webview_window("main") {
                            if window.is_visible().unwrap_or(false) {
                                let _ = window.hide();
                            } else {
                                let _ = window.show();
                                let _ = window.set_focus();
                            }
                        }
                    }
                },
            );

            Ok(())
        })
        .invoke_handler(tauri::generate_handler![
            commands::get_revision,
            commands::get_records,
            commands::search_records,
            commands::get_record_content,
            commands::delete_record,
            commands::toggle_pin,
            commands::batch_delete_records,
            commands::get_settings,
            commands::save_settings,
            commands::clear_all_records,
            commands::winv_takeover_enable,
            commands::winv_takeover_disable,
            commands::winv_takeover_active,
        ])
        .run(tauri::generate_context!())
        .expect("error while running tauri application");
}
