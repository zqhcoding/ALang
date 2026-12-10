# Issue #397: [os·高] spawn 管道 fd 不带 close-on-exec（closeStdin 永不 EOF）；spawn.read() 无上限且可永不返回；os.sleep 占用阻塞 worker 致排队失控

- **分类**: os 模块（子进程管道与线程池）
- **风险**: 高（第二个子进程继承管道端后 EOF 永不到达：SPEC 承诺 closeStdin 即 EOF；read 无界阻塞；第 5 个定时任务延迟从 0.1s 变 3s）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-10，修复提交 `498e001c`，spawn 管道和线程池守卫通过）。

## 现象

1. `os.spawn` 的 pipe/dup2 不设 O_CLOEXEC，子进程只关自己四个 fd：后续任何 spawn/pty/system 子进程继承母进程持有的早期管道端（含写端）→ `closeStdin()` 只关母端副本，早期子进程永远读不到 EOF，`wait()` 挂满超时。全仓仅 socket 模块设了 close-on-exec。
2. `spawn.read()` 的排水循环只在"短读 + 空闲 poll"时退出：子进程持续灌满 8KB 管道则永不返回，主线程无界累积（`yes & yes & wait` 形态）。
3. `os.sleep` 协程路径常驻占用 BlockingWorkQueue（4 worker）之一；system/popen/wait/pty.read 共享同一池：4 个长阻塞后第 5 个任务的延迟按池占用时间计算（实测 0.1s sleep 变 ~3s）。

## 修复方向

pipe 后 fd 全部 FD_CLOEXEC（fork 后 dup2 保持语义）；read 增加"已读字节 + 连续活动写者"判定上限或文档化为"读到 EOF"并推荐 chunk 读取（按 SPEC 定案）；os.sleep 协程路径改事件循环定时器（对齐 time.sleep），或扩池 + 文档化池预算。守卫：双 spawn + closeStdin 的 EOF 时延断言、灌压 read 超时保护探针、5 并发定时任务延迟断言。
