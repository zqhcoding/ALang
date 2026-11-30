# Issue #413: [os/pty/signal/sys/time/debug/logging·低] 平台模块 SPEC 对齐家族

- **分类**: 平台模块（SPEC 对齐批量）
- **风险**: 低（契约细节与 SPEC 不一致；两处影响可用性：logging 未知级别静默关链、debug 断点每指令触发）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P5 批次）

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
