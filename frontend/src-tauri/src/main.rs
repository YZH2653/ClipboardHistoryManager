// Prevents additional console window on Windows in release, DO NOT REMOVE!!
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

fn main() {
    // Win+V提权辅助模式：只跑键盘钩子，不开界面
    if std::env::args().any(|a| a == "--winv-helper") {
        clipboard_history_lib::run_winv_helper();
        return;
    }
    clipboard_history_lib::run()
}
