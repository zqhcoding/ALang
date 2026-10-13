# 179 — [native/pty] pty read/readBytes 恢复错误路径泄漏 PtyAsyncContext（throw 绕过释放）

- **问题编号**: 179
- **问题分类**: 原生模块资源生命周期（pty 恢复错误路径 × throw 豁口）
- **风险等级**: 低-中（每次 poll/read 失败泄漏 ctx（约 100B 级）+ errorMsg（strdup ~30B）；仅协程上下文 pty I/O 错误路径触发，频度低但与 AGENTS.md 泄漏门禁零豁免纪律相悖）
- **日期**: 2026-10-13
- **状态**: resolved（2026-10-13 红军修复：单内三站点 + 同族扫查新增三站点（os.system / fs.writeFile / fs.copyFile）一并收口；守卫 `tests/ut/resume_free/` 红/绿双验；详见 tofix_issue_179_resolved.md。2026-10-13 蓝军验收通过：守卫复跑绿 + 聚焦回归 210/210/210/154 与声明一致 + 独立全量扫查无残余豁口）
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

## 修复记录（2026-10-13，红军）

按单内根因方向收口三站点（消息拷入 `std::string` → `PtyAsyncContextFree(ctx)`
先于 throw → 尾部 return 保留为不可达防御），修法与 `e77e2731` 的 Windows
`PtyReadBytes` 正面样例一致：

1. `modules/pty/pty_adapter.cc` `PtyRead` 恢复错误分支。
2. `modules/pty/pty_adapter.cc` `PtyReadBytes` 恢复错误分支。
3. `modules/pty/pty_adapter_win.cc` `PtyRead` 恢复错误分支（ThrowError 版本）。

### 同族扫查新增三站点（修复时全量 resumeContext 扫查发现，同提交收口）

4. `modules/os/os_adapter.cc` `OsSystem`（原 :179-181）：worker 记录
   `"system: failed to run command"`（:243）后恢复分支直接
   `ThrowError(api, ctx->errorMsg)`，尾部 `OsAsyncContextFree` 不可达。
   同文件 `OsPopen`（:266-293）已是正确范式，`OsSystem` 未同步。
5. `modules/fs/fs_adapter.cc` `FsWriteFile`（原 :1545-1549）变体：errorMsg 为
   空时的 partial-write 分支 `ThrowTypedError("writeFile: partial write")`
   抛出后尾部 `FsAsyncContextFree` 不可达（短写如 ENOSPC 触发）。
6. `modules/fs/fs_adapter.cc` `FsCopy`（原 :1371-1375）同型变体
   （`"copyFile: I/O error during copy"`）。

扫查覆盖结论：其余全部 `resumeContext` 恢复分支（fs readFile/readBytes 走
`RethrowAsyncError`、UTF-8 校验走 `ThrowUtf8ValueErrorCleanup`，http 走
`ThrowHttpCtxError`，socket 走 `ThrowSocketCtxError` + DNS 站点，signal、
time）均已先释放后抛出，无残余豁口。

### 守卫（故障注入，确定性）

`tests/ut/resume_free/`（C++ UT，`-fsanitize=address`）：桩 `LangModuleApi`
直接驱动六站点恢复分支的三个分支（错误 / 成功 / 空结果），断言
a) 异常消息保真（消息在 ctx 释放后仍完整）；b) 每个 case 结束时 ctx 分配块
已释放——用 ASan freed-chunk poison 态判定（`__asan_address_is_poisoned`，
释放块在 quarantine 内保持 poisoned；免解引用、macOS/Linux 双平台确定）。
红/绿双验：从树外 scratch 副本重建"漏 free"变体 → `CtxReleased` FAIL
（exit 1）；修复版 → 全绿（exit 0）。注：macOS 上 LSan 不受支持
（`detect_leaks is not supported`），故不采用 recoverable leak check。
Windows 臂（pty_adapter_win.cc）在本 UT 跳过（POSIX-only，同 raw_mode
先例），待 Windows 实机轮由 pty 类目覆盖。

### 验证

- `tests/ut/resume_free` 经 `tests/run.sh --only pty --with-suites` 构建+运行全绿。
- 聚焦回归 `tests/run.sh --only pty,fs,os,coroutine` 三轮全绿
  （210/210、210/210、154/154）。
- Windows 臂修复为同型镜像（对照 `e77e2731` 正面样例逐行核对），待下一
  Windows 实机套件轮复核（同 #178 处置模式）。
