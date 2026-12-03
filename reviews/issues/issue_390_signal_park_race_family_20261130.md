# Issue #390: [signal·高] disableSignals 唤醒缺 retain（UAF）；native 回调内 waitSignal 孤儿 waiter 忙旋；SIGUSR1 backtrace 非信号安全；SIGURG 假 EINTR

- **分类**: signal 模块 + sysmon（并发与信号安全）
- **风险**: 高（disable 唤醒后 resume 使用已释放内存；孤儿 waiter 永久重投占满一个核；栈捕获可死锁分配器锁）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-03，提交 `c4863ca7`）

## 家族清单

1. `disableSignals` 失败挂起 waiter 时 `CancelWaiterTimer(w); PumpWaiter(w);` 无 `SignalWaiterRetain(w)`（其余两处唤醒点都有）：PumpWaiter 成功路径消费一引用，挂起调用所有权引用被释放 → waiter 被删，VM resume 路径再解引用（UAF）。
2. `waitSignal` 先注册 waiter+timer 再 `CoroBlockWithCleanup2`；nested-native 深度 > 0 时 park 抛 RuntimeError（refusal），已注册的 waiter/timer 成孤儿：timer 到点 PumpWaiter 得 CoroUnblock==1（协程在跑）→ 重投分支 → 永久 post/run/reject 忙旋。
3. SIGUSR1 栈捕获处理器内调 `backtrace()`：glibc 明文非 async-signal-safe（分配 + malloc/dl 锁）——目标线程正在 malloc 时重入可死锁/踩撕裂态，watchdog 反而 abort 健康进程。
4. SIGURG 预停对未注册 native 等待的执行器每 500us 发一次：poll/select/epoll/nanosleep 非 SA_RESTART 重启 → 未包裹 EINTR 重试的 native 调用间歇性失败。

## 修复方向

disable 路径补 retain；park 拒绝路径撤销已注册 waiter/timer（或先查 depth 再注册）；栈捕获改无分配方案（ unwind 句柄预注册/sp 哨兵记录）；预停信号对 registered-wait 之外的阻塞 native 调用退避。守卫：disable×挂起矩阵（ASan）、回调内 waitSignal 后 CPU 占用/事件计数、（诊断轮）USR2 捕获时分配churn 稳定性。

## 修复记录（2026-12-03）

1. **disable 唤醒缺 retain（项 1）**：DisableElementCb 的失败挂起路径补 `SignalWaiterRetain(w)`——对齐 OnSignalDelivery/OnWaitTimer 的所有权形状（PumpWaiter 成功路径消费一引用）。
2. **nested-native 拒绝孤儿 waiter（项 2）**：SigWaitSignal 的 `CoroBlockWithCleanup2` 包 try/catch——park 拒绝（nested native）时 `RemoveAndFreeWaiter(w)`（注销 + 取消 timer + 释放引用）后重抛；孤儿 timer 的永久重投忙旋闭合。socket 侧同形已有 try/catch（本票仅 signal 缺）。
3. **SIGUSR1 栈捕获信号安全（项 3）**：handler 改 SA_SIGINFO 从 ucontext 读 PC/FP/SP 并手工走 FP 链（纯寄存器/内存读，零分配零锁——glibc backtrace() 非 async-signal-safe）；合理性检查（16 对齐、单调递增、距 SP 8MB 界、返回地址非近零）约束野链，FP 缺失帧提前截断（诊断降级可接受）。`backtrace_symbols` 格式化仍在 sysmon 线程 handler 外。
4. **SIGURG 假 EINTR 退避（项 4）**：SysmonPoll 预停目标补 `!frozen`（dispatch-tick 一轮无进度 = 执行器冻结在未注册 native 调用内，ping 无法到达 cadence 检查且 poll/select 型 native 只会被 EINTR 破坏）；registered-wait 深度判别保留。主线程执行器同型。卡死面由 retake 队列冲刷 + watchdog 覆盖，公平性不变。

守卫：`tests/signal/test_signal_disable_wake_refusal.al`（disable 唤醒挂起 waiter ≤3s 且 disabled 结果；[1].map 回调内 waitSignal RuntimeError 拒绝 + 拒绝后 3 次正常等待 ≤1.5s 无忙旋）。项 3/4 的判别形态（ASan UAF、dump 质量、EINTR 计数）属诊断轮，票内记录。焦点回归 `--only signal` 全绿。
