# v2.1.0.0 更新日志（2026-12-24）

## 新功能：接管 Win+V

设置页新增「接管 Win+V」开关（参考 Argus 替换任务管理器的思路）：开启需管理员
授权，开启后按 Win+V 不再打开系统剪贴板，改为显示本应用窗口；关闭即恢复。
提权辅助进程 + 低级键盘钩子实现，不改注册表、不留系统痕迹。
用例：WinVTracker 10 项单测 + 实测拦截/唤窗/退出全链路（见 devlog）。

## P0 数据正确性（5 项，全部修复）

1. **重启后记录 ID 撞号丢数据**：加载旧记录后 ID 计数器推进到 max(id)+1；写入返回值检查，撞号显式失败
2. **最大记录数不生效**：数量限制作用于全量容器 `G_Records`（旧代码挂在即刻清空的中转容器上）
3. **全置顶清理死循环**：清理函数带删除标记，无可删项时安全退出
4. **图片花屏**：DIB 位数据指针跳过信息头+调色板（含 BI_BITFIELDS 掩码、8 位调色板），top-down DIB 解码后翻转校正
5. **监听重复注册**：只保留 Initialize 一处注册与线程退出一处注销

## P1 性能（4 项，全部修复）

6. **全表重写** → 单条增量写入 + WAL + synchronous=NORMAL + timestamp 索引 + 毫秒时间戳
7. **每 2 秒 10MB 拷贝** → 瘦身列表（~424B/条）+ 正文详情接口 + 修订号增量拉取
8. **去重线性扫描** → 哈希集合常数时间判断
9. **编码器重复枚举** → PNG CLSID 进程内缓存

## P2 可靠性（6 项修复，1 项推迟）

10. 剪贴板打开重试 5 次×20ms
11. 图片去重改为全像素校验和（宽×高×校验和键），移除 10 秒时间窗
12. UTF-8 码点边界截断（TruncateUtf8Bytes）
13. 数据目录迁至 `%LOCALAPPDATA%\ClipboardHistoryManager\`，宽字符目录接口
14. 敏感内容加密（DPAPI）：**推迟 v2.2.0.0**
15. 单字符内容保留（仅过滤纯空白）
16. 关闭竞态修复（线程未结束不销毁临界区）

## P3 结构（4 项采纳，其余推迟）

17. 单一数据源（采纳，P0 根因）
18. 临界区瘦身（采纳轻量版：重 I/O 在锁外，锁内内存操作+单条DB写；写线程方案暂缓）
19. 增量更新（采纳修订号方案替代真推送）
20. 跨语言结构体瘦身（采纳）
21. 存储模块拆分（推迟）
22. schema 版本号（采纳，PRAGMA user_version，v1→v2 迁移）
23. 错误处理 + 日志（采纳，Logger 滚动日志 + 写路径返回值检查）
24. 单元测试（采纳，tests/）

## 发版前代码审查修复（15 项）

迁移失败回滚与半成品清理、迁移后图片路径重写、DIB 头校验（堵整数回绕溢出）、DB 写失败回滚内存、
上限调低立即生效、dedupKey 持久化（重启后图片去重不丢）、去重键归零释放、日志线程安全、
关闭不销毁临界区、搜索结果实时化、图片文件名加 PID、FFI 缓冲 10000、自启路径加引号。
详见 devlogs/2026-12-24.md。

## 附带清理

- 移除 ffi.rs 中已无实现的 `FfiCopyToClipboard` 死代码声明
- `get_record_content` 不再全量拉取（改调详情接口）
- types/index.ts 移除 hotkey 残留字段

## 测试用例（先失败后通过）

| 缺陷 | 复现用例（修复前失败） | 修复后用例 |
| --- | --- | --- |
| ID 撞号 | legacy-id-collision | next-id-after-load-no-collision |
| 清理死循环 | legacy-cleanup-infinite-loop | cleanup-all-pinned-terminates |
| UTF-8 乱码 | legacy-utf8-mojibake | utf8-truncate-boundary |
| 图片花屏 | legacy-dib-bits-pointer | decode-dib-top-left-pixel 等 |
| 图片哈希误判 | legacy-image-hash-collision | image-checksum-differs-full-buffer |
| 写入静默丢记录 | legacy-save-silent-loss | storage-insert-conflict-fails-loud |
