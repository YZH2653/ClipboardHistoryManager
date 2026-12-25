# 历史剪贴板管理器

一个轻量级的Windows历史剪贴板管理软件，自动记录您复制的所有内容，方便随时查看和再次使用。

## ✨ 功能特性

- **自动记录**：复制的文字和图片会自动保存到本地
- **历史查看**：按时间倒序显示所有记录，最新复制的内容排在最前面
- **搜索功能**：支持文字搜索和时间搜索（日期、时间、年月）
- **置顶功能**：重要内容可以置顶，固定在列表顶部
- **删除功能**：不需要的记录可以手动删除，支持批量删除
- **快速复制**：点击卡片即可复制内容到剪贴板
- **过期清理**：自动清理超过保留期限的记录
- **系统托盘**：关闭窗口时最小化到系统托盘，双击恢复
- **单实例**：防止重复打开，再次启动时恢复已有窗口
- **接管 Win+V**：可选开启（管理员授权），按 Win+V 直接打开本应用，替代系统剪贴板面板
- **设置管理**：保留天数、最大记录数、开机自启等配置

## 🚀 快速开始

### 环境要求

- Windows 7/8/10/11
- [Node.js 18+](https://nodejs.org/) (LTS)
- [Rust](https://rustup.rs/) (通过 rustup 安装)
- [MinGW-w64](https://www.mingw-w64.org/) (GCC 编译器)

### 开发运行

```bash
# 进入前端目录
cd frontend

# 安装依赖
npm install

# 启动开发模式
npm run tauri dev
```

### 打包发布

```bash
cd frontend
npm run tauri build
```

打包后的文件位于 `frontend/src-tauri/target/release/bundle/`

## 📁 项目结构

```
ClipboardHistoryManager/
├── frontend/                # Tauri + React 应用
│   ├── src/                 # React 源码
│   ├── src-tauri/           # Rust 桥接层
│   └── package.json         # Node.js 依赖
├── ffi_bridge.cpp           # C++ FFI 桥接层（单一数据源）
├── ClipboardManager.h/cpp   # 剪贴板解析（Win32 API）
├── Storage.h/cpp            # SQLite 存储管理
├── RecordUtils.h/cpp        # 纯函数（ID/清理/截断/DIB解析）
├── Logger.h/cpp             # 滚动文件日志
├── sqlite3.h/c              # SQLite 引擎
├── json.hpp                 # JSON 解析库
├── tests/                   # 单元测试
├── docs/                    # 项目文档
├── versions/                # 版本历史
└── devlogs/                 # 开发日志
```

## 🛠️ 技术栈

| 层级 | 技术 | 用途 |
|------|------|------|
| 前端 UI | React + Ant Design | 界面展示和交互 |
| 桌面框架 | Tauri 2.x | 窗口管理和系统集成 |
| 桥接层 | Rust FFI | 连接前端和 C++ 后端 |
| 后端核心 | C++17 + Win32 API | 剪贴板监听和数据处理 |
| 数据库 | SQLite3 | 本地数据存储 |
| 图片处理 | GDI+ | 截图捕获和保存 |

## 架构

```
React 前端 → Tauri invoke → Rust FFI → C++ 后端
                                    ↓
                              剪贴板监听线程
                              (AddClipboardFormatListener)
                                    ↓
                              SQLite 数据库
```

## 🔍 搜索格式

| 格式 | 示例 | 说明 |
|------|------|------|
| 完整日期 | `2026-05-31` | 搜索指定日期的记录 |
| 短日期 | `05-31` | 搜索月-日的记录 |
| 年月 | `2026-05` | 搜索指定年月的记录 |
| 时间 | `17:10` | 搜索指定时间的记录 |
| 文字 | `剪贴板` | 搜索包含关键词的记录 |

## ⚙️ 配置说明

- **保留天数**：默认保留最近3天的记录（可选1天/3天/5天/7天/30天/永久）
- **最大记录数**：默认最多保存1000条记录
- **开机自启**：通过 Windows 注册表实现
- **最小化到托盘**：默认开启
- **数据存储位置**：`%LOCALAPPDATA%\ClipboardHistoryManager\clips\`（数据库、图片、日志）

## 📝 更新日志

### v2.1.0 (2026-12-24)
- ✨ 新增「接管 Win+V」：按 Win+V 打开本应用（管理员授权，可随时关闭）
- 🔧 修复重启后记录ID撞号导致记录丢失（P0）
- 🔧 修复最大记录数设置不生效（P0）
- 🔧 修复全置顶时清理死循环卡死（P0）
- 🔧 修复图片花屏（DIB位数据指针错误，P0）
- 🔧 保存改为增量写入，开启WAL，时间戳改毫秒（性能）
- 🔧 列表接口瘦身，正文按需获取，修订号增量拉取（性能）
- 🔧 图片去重改为全图像素校验和（可靠性）
- 🔧 数据目录迁移到用户本地应用数据（Program Files 可用）
- 🔧 剪贴板打开重试、UTF-8边界截断、单字符内容保留
- 🔧 关闭流程竞态修复、重复监听注册移除
- ✨ 新增滚动文件日志与单元测试（tests/）

### v2.0.0 (2026-08-25)
- ✨ 全新 Tauri + React 架构
- ✨ C++ 后端通过 FFI 桥接
- ✨ 现代化 UI 设计（Ant Design）
- ✨ 系统托盘集成
- ✨ 单实例防止重复打开
- ✨ 自动刷新（每2秒轮询）
- ✨ 线程安全的剪贴板监听

### v1.9.0 (2026-08-23)
- ✨ 全局快捷键支持
- ✨ 防重复打开功能

### v1.0.0 ~ v1.8.0 (2026-05 ~ 2026-08)
- ✨ Win32 原生 UI
- ✨ 剪贴板监听和记录
- ✨ 系统托盘、开机自启
- ✨ 批量删除、清理规则

## 📄 许可证

本项目基于 [MIT License](LICENSE) 开源。

**第三方组件**：SQLite3（[Public Domain](https://sqlite.org/copyright.html)，`sqlite3.c/h`）、
nlohmann/json（[MIT](https://github.com/nlohmann/json/blob/develop/LICENSE.MIT)，`json.hpp`），
均随源码分发；其余依赖（Tauri、React、Ant Design、GDI+ 等）经包管理器/系统组件引入，见各自许可。

Copyright (c) 2026 YZH2653

## 👨‍💻 作者

YZH2653

GitHub：[YZH2653/ClipboardHistoryManager](https://github.com/YZH2653/ClipboardHistoryManager)

## 📧 联系方式

更多问题请联系 yzh2653@163.com

---

**如果这个项目对您有帮助，请给个⭐Star支持一下！**
