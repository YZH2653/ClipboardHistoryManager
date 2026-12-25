# 历史剪贴板管理器 - 项目指引

## 项目概述
一个运行在Windows平台上的历史剪贴板软件，自动记录用户的复制内容，支持查看、搜索、管理历史记录。

## 技术栈

### 前端（Tauri + React）
- Tauri 2.x（桌面应用框架）
- React 18.x（UI 框架）
- TypeScript 5.x（类型安全）
- Ant Design 5.x（UI 组件库）
- Vite 5.x（构建工具）

### 后端（C++ FFI）
- C++17 标准
- MinGW-w64 (GCC) 编译器
- Win32 API（剪贴板监听 `AddClipboardFormatListener`）
- SQLite3（数据存储）
- nlohmann/json（JSON 解析）
- GDI+（图片捕获）

### 桥接层（Rust FFI）
- Rust 通过 `extern "C"` 调用 C++ 后端
- `cc` crate 自动编译 C++ 源文件
- `CRITICAL_SECTION` 保证线程安全

## 项目结构
```
ClipboardHistoryManager/
├── frontend/                # Tauri + React 应用
│   ├── src/                 # React 源码
│   │   ├── components/      # 通用组件（MainLayout）
│   │   ├── pages/           # 页面（HistoryPage、SettingsPage、AboutPage）
│   │   ├── styles/          # 全局样式
│   │   ├── types/           # TypeScript 类型
│   │   └── utils/           # API 封装
│   ├── src-tauri/           # Rust 桥接层
│   │   ├── src/
│   │   │   ├── commands.rs  # Tauri 命令（调用 FFI）
│   │   │   ├── ffi.rs       # FFI 绑定（调用 C++）
│   │   │   ├── lib.rs       # 应用注册 + 托盘
│   │   │   └── main.rs      # 入口
│   │   ├── build.rs         # 自动编译 C++（cc crate）
│   │   └── tauri.conf.json  # Tauri 配置
│   └── package.json         # Node.js 依赖
├── ffi_bridge.cpp           # FFI 桥接层（单一数据源 G_Records）
├── ClipboardManager.h/cpp   # 剪贴板解析（无状态解析器）
├── Storage.h/cpp            # SQLite 增量读写 + schema 迁移
├── RecordUtils.h/cpp        # 纯函数（ID/清理/截断/DIB解析）
├── Logger.h/cpp             # 滚动文件日志
├── sqlite3.h/c              # SQLite 引擎
├── json.hpp                 # nlohmann JSON
├── tests/                   # 单元测试（run_tests.sh）
├── docs/                    # 项目文档
├── versions/                # 版本历史
└── devlogs/                 # 开发日志
```

> 运行时数据在 `%LOCALAPPDATA%\ClipboardHistoryManager\clips\`（history.db、images/、logs/），不再放在安装目录。

## 架构说明

```
React 前端 → Tauri invoke → Rust commands.rs → ffi.rs → C++ ffi_bridge.cpp → ClipboardManager/Storage
```

### 数据流
1. 剪贴板变化 → `WM_CLIPBOARDUPDATE` → C++ 解析线程捕获 → 增量写入 SQLite（单条 INSERT）
2. 前端每 2 秒查询修订号（8 字节）→ 有变化才拉取瘦身列表 → 更新 UI
3. 用户操作（删除/置顶）→ Rust FFI → C++ 内存+DB 增量修改（UPDATE/DELETE）

### 线程安全
- C++ 使用 `CRITICAL_SECTION` 保护 `G_Records`（唯一数据源）
- 图像解码、PNG 落盘、剪贴板读取在锁外完成，锁内只做内存操作与单条DB写
- 去重通过内容哈希集合（`G_DedupKeys`），防止复制按钮触发重复记录

## 开发命令

### 构建
```bash
cd frontend
npm run tauri build    # 打包应用（自动编译 C++ + Rust + React）
```

### 开发
```bash
cd frontend
npm run tauri dev      # 开发模式（热重载）
```

## 开发规范

### C++ 代码风格
- 缩进：4 个空格
- 大括号：Allman 风格（左大括号单独换行）
- 命名：PascalCase（函数、变量）
- 全局变量：G_ 前缀
- 注释：单行，≤30 字符

### TypeScript/React 代码风格
- 函数组件 + TypeScript
- Ant Design 组件库
- camelCase 命名

### Git 工作流
- 每个版本创建独立分支 `vX.Y.Z.W`
- 测试通过后合并到 main
- 打版本标签

## 验收硬规则（2026-12-19 起，强制）

1. **没有失败用例，不算修复**：任何「已修复」结论必须附一个先失败、后通过的用例；没有用例只能称「已修改」
2. **涉及重启后、断电后、并发下的行为，必须写明验证方式**，不能只写「已处理」
3. **文档中的每条承诺必须能指到代码位置和验证方式**；指不到的，从文档里删掉

> 生命周期与异常路径逐场景清单见 [docs/lifecycle-checklist.md](docs/lifecycle-checklist.md)（发版前逐行确认）。
> 最小验证链：关键纯函数单测（tests/）+ 核心路径 smoke + CI（.github/workflows/tests.yml，push 时跑单测）。

## 发版前自查清单（逐项打勾才发版）

| 序号 | 检查项 | 通过标准 |
| --- | --- | --- |
| 1 | 核心路径能跑通 | 从启动到产出结果，全程无人工干预 |
| 2 | 重启后数据完好 | 杀掉进程再启动，此前数据完整可见 |
| 3 | 异常退出可恢复 | 强杀进程后再次启动，不崩溃、不丢已有数据 |
| 4 | 设置项真实生效 | 每改一项设置，都能在行为上观察到变化 |
| 5 | 单实例有效 | 重复启动不会出现两个实例同时写数据 |
| 6 | 外部依赖缺失有提示 | 服务没启动时，给出明确可操作的提示 |
| 7 | 密钥不落明文 | 配置文件中不含可直接读取的密钥 |
| 8 | 日志可定位问题 | 出故障后能在日志里找到原因 |
| 9 | 安装路径无写权限时可用 | 装在 Program Files 下仍能正常读写数据 |
| 10 | 打包体积与内存可接受 | 与同类工具相比不处于明显劣势 |
| 11 | README 与实现一致 | 文档描述的每个功能都真实存在 |
| 12 | 许可证与第三方声明齐全 | 引用他人代码或服务时写清边界 |

> 来源：《代码开发工作方式观察与建议》（2026-12-19）。最小验证链：关键纯函数单测 + 核心路径 smoke + CI。
