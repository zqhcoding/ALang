# Issue #413: [os/pty/signal/sys/time/debug/logging·低] 平台模块 SPEC 对齐家族

- **分类**: 平台模块（SPEC 对齐批量）
- **风险**: 低（契约细节与 SPEC 不一致；两处影响可用性：logging 未知级别静默关链、debug 断点每指令触发）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-07 修复合入，P5 批次；#9 Windows 实机验证随远端批次）

## 家族清单

1. `os.popen` 模式表 SPEC 记 r/w/rb/wb，实现只收 r/w（守卫钉住拒绝）——按裁决改 SPEC 行或扩展实现（二选一，倾向改 SPEC）。
2. debug：断点每指令触发一次（非"行变化时"）；`CheckDebugBreak` 后 hook 内异常被吞；`setTrace` hook 返回函数改全局钩子（SPEC 承诺帧局部 tracer）；step/next 在同一行重触发。
3. logging：未知级别字符串/void 存入 setLevel 后整条 logger 链静默失效（critical 也丢，无诊断）；`addLevelName` 注册名不可用；`removeHandler` 未附着抛 ValueError；`basicConfig` 换 handler 不 close。
4. `StartBackend` 失败重试假成功（call_once 捕获 started 局部默认 true）。
5. sys：`frame(2^31/2^32)` int 截断、`processMemory` 同型、`frame(void)` 返回 0 帧、`sys.exit(2.0)` 退出 0、`sys.path` 缺真实搜索路径项。
6. time：额外参数静默、`sleep(NaN/inf)` UB、`gmTime(NaN)` 平台相关值、waitSignal 超时 32 位截断（2^32 ms 变 1s）。
7. os：`enableSignals(["SIGUSR1","BOGUS"])` 部分应用后才抛；kill 负 pid 文案引导到 -1 广播（-1 是全用户广播而非进程组）；isatty fd 截断（2^32 → 0）；chDir/chmod/hostname 与 pty 全部错误缺 `.errno`（fs 同类有）。
8. signal：enableSignals 用 pthread_sigmask 解锁全部可等信号（覆盖嵌入者掩码）；enable SIGUSR1/2 静默替换 VM 自身 dump/栈捕获处理器（Linux 上 sysmon 栈捕获变幻影信号）。
9. Windows：enableSignals 后 Ctrl+C/Ctrl+Break 永远被吞（handler 先装、返回 TRUE 抑制默认终止，与是否 enable 无关）。

## 修复方向

逐项按 SPEC 对齐（#1 倾向改 SPEC 行）；logging 级别校验（TypeError）；debug 断点行变化门 + hook 异常传播；平台项标注远端 Windows 验证。守卫：每项一守卫（logging 级别矩阵、断点命中计数、isatty 越界、部分应用）。

## 修复记录（2026-12-07）

1. **os.popen 模式表**：复核确认已闭合——实现仅收 r/w 并带引导性 ValueError，SPEC 行（zh/en）与 `tests/os/test_os_popen_modes.al` 均已就位，无代码改动。
2. **debug/trace**：`CheckDebugBreak` 增加**每帧**行变化门（`Frame::lastDebugLineno`，帧进入重置）——断点与 step/next 每行转换只触发一次，行内调用返回不再重触发（全局门会被调用帧压入重置，故状态放帧上）；hook 内异常改为清理暂停态后**重新抛出**（在断点处浮出，不再吞掉）；`sys.setTrace` 钩子返回函数改为**帧局部 tracer**（`Frame::traceLocalHook`，GC 全登记：ForEachFrameStackSlot/可达性/三处析构/PushFrame 重置），"call" 事件恒走全局钩子，钩子异常自动清除所抛钩子并吞掉（追踪不改程序流）。SPEC 已有帧局部承诺，无需改文。
3. **logging**：`_resolveLevel` 严格化——未知名称字符串/void/非 int 抛 TypeError（存入无效级别整链静默失效，必须在调用点报错）；`addLevelName` 注册名经反查可用（setLevel("TRACE")）；`basicConfig` 换 handler 先 close 旧集（FileHandler 释放句柄）；removeHandler 未附着抛 ValueError 复核已闭合（list.remove 语义既有）。
4. **StartBackend（POSIX）**：started 改文件态静态标志——call_once 失败后重试不再假成功；Windows 侧无失败路径，恒真不变。
5. **sys**：`frame` int64 域窄化（2^31/2^32 钳底帧、负 64 位 void，不再回绕）；`exit` 非 int 抛 TypeError、void 视为 0（对齐 exit() 内置先例，SPEC 参数行 zh/en 同步）；`processMemory` pid 超 32 位域 TypeError；`sys.path` 四项真实搜索顺序——入口脚本目录（新 ABI 尾槽位 `GetEntryDirectory`，append-only 兼容，module_api 实现 + VM `EntryDirectory()` 访问器）、AL_MODULE_PATH、exe 相对 lib、`/usr/lib/alang`（与 module_loader 顺序互注同步）。
6. **time**：`sleep`/`localTime`/`gmTime`/`strftime` 严格 arity（额外参数 TypeError）；`sleep(NaN/inf)` 与时间戳 NaN/inf → ValueError（直达定时器原语是未定义行为）；`waitSignal` timeoutMs 超 2^32 上界 ValueError（32 位毫秒定时器回绕即提前唤醒）。
7. **os**：`isatty` fd 超 32 位域 ValueError（2^32 回绕到 0 会误报 stdin 的 tty 判定）；`chDir`/`chmod`/`hostname` 错误挂 `.errno`（ThrowOsErrnoError，对齐 fs 同类）；kill 负 pid 守卫复核已闭合（前期批次，信息为 process-group forms not available）。
8. **signal**：`SIGUSR1`/`SIGUSR2` 运行时保留（表 waitable=false，对齐 SIGURG 先例）——enable/wait 抛 ValueError、names() 不含、number() 仍解析；`enableSignals` 两遍原子化（先全表校验名称与门控再安装；安装失败回滚本次已启用项）；POSIX 改**按信号解锁**（`UnblockSignalForDelivery` 在安装点调用，移除 StartBackend 的全量 pthread_sigmask 解锁，不覆盖嵌入宿主掩码）；Windows `ConsoleCtrlHandler` 仅在信号已启用时返回 TRUE，未启用返回 FALSE——Ctrl+C/Ctrl+Break 保持默认终止语义（实机验证随远端批次）。
9. **Windows Ctrl+C**：代码侧合入（见 8），SetConsoleCtrlHandler 返回值与 enable 状态挂钩；Windows 实机验证标注远端批次。

SPEC 同步（zh+en）：sys.path/sys.exit 参数行、time sleep 与 localTime/gmTime 异常表（NaN/inf）、logging setLevel×2 与 basicConfig 行、signal 覆盖范围（保留信号）与 enableSignals 原子性、signal 前言（按信号解锁 + Windows 默认终止）、pty spawn/write/read/setSize 异常表 errno 列、治理门控段（SIGUSR1/2 移出 CapabilityError 名单）。门控 SPEC 测试同步：protected 断言原匹配到复现文件名（sig_child_protected.al）属虚过，改为断言 CapabilityError 类名；SIGUSR1/2 改断言 ValueError 保留语义。

守卫：`tests/logging/test_level_validation.al`（级别矩阵/注册名/basicConfig）、`tests/sys/test_sys_path.al`、test_sys_frame/test_sys_errors/test_time_errors/test_os_isatty/test_os_errors 扩展、`tests/signal/test_signal_enable_atomicity.al`、test_signal_names_number 扩展（保留信号 + names 排除）、`tests/debug/test_debug_line_gate.al`（行门：行内调用只触发一次 + 同行循环一次）、`tests/debug/test_debug_hook_exception.al`（.expected 退出 1）、`tests/sys/test_sys_trace_local.al`（帧局部移交 + 异常自动清除）；六个信号测试自投递信号迁移（USR1/2 → CONT/ALRM）。

验证：`bash tests/run.sh --only debug,logging,sys,time,os,signal,pty,io,class --fresh --with-suites` 四轮全绿（180/152/151/12 + SPEC 438 + UT/mem）；ABI 头文件改动为尾槽位追加（GetEntryDirectory），随提交声明。
