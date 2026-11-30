# Issue #390: [signal·高] disableSignals 唤醒缺 retain（UAF）；native 回调内 waitSignal 孤儿 waiter 忙旋；SIGUSR1 backtrace 非信号安全；SIGURG 假 EINTR

- **分类**: signal 模块 + sysmon（并发与信号安全）
- **风险**: 高（disable 唤醒后 resume 使用已释放内存；孤儿 waiter 永久重投占满一个核；栈捕获可死锁分配器锁）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码确证 disable 路径缺 retain（对比 OnSignalDelivery/OnWaitTimer 均先 retain）；P1 批次）

## 家族清单

1. `disableSignals` 失败挂起 waiter 时 `CancelWaiterTimer(w); PumpWaiter(w);` 无 `SignalWaiterRetain(w)`（其余两处唤醒点都有）：PumpWaiter 成功路径消费一引用，挂起调用所有权引用被释放 → waiter 被删，VM resume 路径再解引用（UAF）。
2. `waitSignal` 先注册 waiter+timer 再 `CoroBlockWithCleanup2`；nested-native 深度 > 0 时 park 抛 RuntimeError（refusal），已注册的 waiter/timer 成孤儿：timer 到点 PumpWaiter 得 CoroUnblock==1（协程在跑）→ 重投分支 → 永久 post/run/reject 忙旋。
3. SIGUSR1 栈捕获处理器内调 `backtrace()`：glibc 明文非 async-signal-safe（分配 + malloc/dl 锁）——目标线程正在 malloc 时重入可死锁/踩撕裂态，watchdog 反而 abort 健康进程。
4. SIGURG 预停对未注册 native 等待的执行器每 500us 发一次：poll/select/epoll/nanosleep 非 SA_RESTART 重启 → 未包裹 EINTR 重试的 native 调用间歇性失败。

## 修复方向

disable 路径补 retain；park 拒绝路径撤销已注册 waiter/timer（或先查 depth 再注册）；栈捕获改无分配方案（ unwind 句柄预注册/sp 哨兵记录）；预停信号对 registered-wait 之外的阻塞 native 调用退避。守卫：disable×挂起矩阵（ASan）、回调内 waitSignal 后 CPU 占用/事件计数、（诊断轮）USR2 捕获时分配churn 稳定性。
