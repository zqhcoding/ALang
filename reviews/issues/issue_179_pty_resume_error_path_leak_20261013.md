# 179 — [native/pty] pty read/readBytes 恢复错误路径泄漏 PtyAsyncContext（throw 绕过释放）

- **问题编号**: 179
- **问题分类**: 原生模块资源生命周期（pty 恢复错误路径 × throw 豁口）
- **风险等级**: 低-中（每次 poll/read 失败泄漏 ctx（约 100B 级）+ errorMsg（strdup ~30B）；仅协程上下文 pty I/O 错误路径触发，频度低但与 AGENTS.md 泄漏门禁零豁免纪律相悖）
- **日期**: 2026-10-13
- **状态**: open（蓝军审计 `b24f589..HEAD` 波次静态发现；无动态守卫）
- **发现路径**: 蓝军逐提交审计中核对 `e77e2731`（Windows readBytes 补齐）与 POSIX 臂的契约对齐时发现同族站点未同步

## 现象（静态证据，代码路径确定）

恢复路径（`api->resumeContext != nullptr`）错误分支先 `ThrowTypedError`/`ThrowError`
再依赖函数尾部的 `PtyAsyncContextFree(ctx)` 释放——Throw* 家族以 C++ 异常穿越
调用末扫除（`#63` 既有定性：throw 路径绕过 CleanupUnconsumedArgs），异常展开后
尾部释放不可达，泄漏两块内存：

1. `modules/pty/pty_adapter.cc` `PtyRead`（POSIX 臂，约 :234-236）：
   `result = api->MakeString(""); api->ThrowTypedError(api, "OSError", ctx->errorMsg);`
   → 泄漏 `ctx`（calloc）+ `ctx->errorMsg`（strdup，"pty.read: poll failed"/"read failed"）。
2. `modules/pty/pty_adapter.cc` `PtyReadBytes`（约 :580-582）：同型
   （"pty.readBytes: poll failed"/"pty.readBytes: read failed"）。
3. `modules/pty/pty_adapter_win.cc` `PtyRead`（Windows 臂，ThrowError 版本）：同型。

对照正面样例：`e77e2731` 新增的 `pty_adapter_win.cc` `PtyReadBytes` 已按
AGENTS.md「throw 路径绕过调用末扫除」纪律实现——消息拷入 `std::string` →
`PtyAsyncContextFree(ctx)` 先于 `ThrowTypedError` → 尾部 return 不可达亦无泄漏。
同族三站点未同步该修法。

## 影响

- 每次协程上下文 pty 读失败（子进程异常退出导致 poll/read 返回错误等）固定泄漏
  两块堆内存；长驻宿主反复重试读失败时线性累积。
- 泄漏量小、触发面窄，非功能性缺陷；属 `#63` 泄漏门禁纪律的残余豁口
  （MakeString 消息本体已由扫除覆盖，漏的是调用方自有 ctx 结构）。

## 根因方向

三站点恢复错误分支按 `PtyReadBytes`（Windows）的既有修法收口：消息拷贝为
`std::string` → `PtyAsyncContextFree(ctx)` → 再 throw；尾部 return 保留为不可达
防御即可。

## 复现

静态证据即上列代码路径（file:line）；动态复现需注入协程上下文 pty poll/read
错误（子进程非正常退出窗口），现无守卫。建议随修复补一个故障注入守卫
（mock 句柄或子进程异常退出竞窗）。
