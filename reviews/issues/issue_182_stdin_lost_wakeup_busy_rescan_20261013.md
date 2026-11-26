# 182 — [vm/coroutine] 忙碌主循环下 stdin 唤醒丢失（fd 饥饿）：channelSelect 忙重扫绕过全部 fd 交付路径

- **问题编号**: 182
- **问题分类**: VM 事件循环 × 协程 I/O 唤醒（丢失唤醒 / fd 饥饿）
- **风险等级**: 高。下游全屏 TUI 在 macOS Terminal.app 上必然出现整个应用冻结：图片预览
  显示后所有输入无响应、CPU 100%。任何"主协程持续执行指令 + 读者 park 在 stdin"的形状都会
  触发
- **日期**: 2026-10-13
- **状态**: resolved（2026-10-13 三笔修复：`04ff3415` 补齐 POSIX PollStdinOnce 实现；
  `caf5eb06` 在忙碌非等待路径补上时间门控的 fd 交付守卫；`af6d4322` 把守卫块收敛为仅 POSIX
  启用（Windows console 存在伪唤醒回归，见 #183）。守卫
  `tests/pty/test_pty_stdin_readraw_busy_wake.al` 从 5/5 失败转为 8/8 通过。ALang 全量
  1143+1121+247 三轮全部通过；Windows 全量套件回到基线失败集，无新增回归）
- **发现路径**: 下游 TUI（FreeAccess）macOS Terminal.app 图片预览冻结问题的运行中现场
  排查：进程以 100% CPU 转渲染循环，`FIONREAD(ttys000)=1022`（tty 输入队列接近满），而 VM
  转储显示 `Stdin-Blocked Coroutines: 1`（读者 park 在 readRaw）。字节在内核队列里，读者在
  沉睡，唤醒永久丢失

## 现象（实测证据）

1. 下游 TUI 冻结进程：`sample` 显示主线程 100% 在 `RunCoroSlice`（渲染管线循环），kevent
   采样为零，`RunEventLoop`（阻塞泵）在整个冻结窗口从未执行。同一窗口内核 tty 队列积压
   1022 字节无人读。
2. 最小复现（`tests/pty/test_pty_stdin_readraw_busy_wake.al`）：pty slave 上读者协程 park
   在 `readRaw(1)`，主协程每轮执行指令，再加 1ms 有界 `channelSelect` 重扫。父进程写入的
   token 永远无法唤醒读者（修复前 5/5 失败，修复后 8/8 通过）。
3. VM 诊断转储（SIGUSR2）：`readyQueue_` 仅剩主协程（RUNNING），worker 全部 idle，GC 计数
   全零，说明调度器健康，排除死锁与 M:N 调度缺陷。watchdog 的三项检查
   （stale-timer/quiescent-pump/heartbeat）按设计全部不触发。忙碌活锁在 VM 视角下属于
   "健康进展"。

## 根因（两层叠加）

1. **`RunCoroUntilDone` 的 `anyWaiting` 只统计 `CORO_WAITING`**：`channelSelect` 的 park
   走 `CoroBlock`，挂起为 SUSPENDED 并带 5ms 轮询 timer（非 WAITING），其超时重扫每轮由
   `FireExpiredTimers` 直接驱动。在主协程"忙重扫"的形态下，`totalInsts > 0` 每轮成立，但
   `anyWaiting` 始终为 0。时间门控 fd 守卫与阻塞泵（anyWaiting 分支）全部不可达，
   `RunEventLoop` 永不执行，stdin watcher 回调（`StdinReadyCallback`）也就永不触发。
2. **`PollStdinOnce` 仅 Windows 有实现体**（整个函数体在 `#ifdef _WIN32` 内，POSIX 编译为
   空函数）：即便可达，macOS/Linux 上的 stdin 饥饿保护也是空操作。Windows 路径本有实现，
   但同样被 (1) 堵在不可达处。

## 影响

- 下游事件驱动 TUI（主循环以 `channelSelect(recv, 帧间隔)` 作为帧等待）在 macOS/Linux 上：
  输入触发流控（tty 队列满），读者 park，唤醒丢失，最终永久冻结。又因 CPU 满转，表现为
  "卡死"而非"无响应等待"。
- 纯 `channelSelect` 用户（无 stdin）：重扫继续工作（FireExpiredTimers 驱动），无功能损害。
  损害范围精确限于"fd watcher + 忙碌主循环"这一组合。

## 修复

1. `event_loop.cc` `PollStdinOnce` 补 POSIX 实现：`poll(fd0, POLLIN, 0)` 加 `FIONREAD`
   门控（pump 上下文零字节时不触发 EOF 边沿，镜像 Windows 契约），命中后触发已注册的
   stdin watcher 回调。
2. `drive.cc` `RunCoroUntilDone` 的非 WAITING 忙碌路径补时间门控守卫（仅 POSIX 编译，见
   跨平台一节）：依次执行 `ProcessPosts`（落实 watcher 注册的 post）、stdin 门控直查
   （50ms）、stdout 门控阻塞泵（20ms，由 kick timer 作最终保证）。
3. Windows console 的伪唤醒（CONIN$ 有 pending 记录但没有真实按键）使忙碌路径直查在
   Windows 上回归了两个 console-path 测试，因此守卫块用 `#ifndef _WIN32` 收敛为仅非
   Windows 编译。Windows 忙碌路径的 stdin 交付维持原状（仍不可达）。安全交付需要
   record-vs-keystroke 消费协议，另立 #183（open）跟踪。

## 跨平台覆盖

- **macOS / Linux**：修复完整（共享 `#else` POSIX 分支，`poll`+`FIONREAD` 均为可移植调用；
  kqueue/epoll 变体未触碰）；守卫用例通过。
- **Windows**：`(1)` 的 anyWaiting 缺口同样存在，也同样修复（守卫块为共享代码）。但
  Windows 一侧的 stdin 交付维持旧行为（守卫块不编译），忙碌路径的 stdin 饥饿在 Windows
  未修（#183 open）。修复前基线套件的失败集（fs_finalize 崩溃、stdout_backpressure、gc
  套件等 6 项）与修复后一致，无新增回归。
- 常规文件 stdin：走同步读路径（`StdinReadsSync`），从不注册 watcher，不受影响（三平台一致）。

## 复现命令

```
bash tests/run.sh --test pty/test_pty_stdin_readraw_busy_wake.al
# 修复前：round 1 token 永不唤醒（红，稳定复现）；修复后：3 轮全醒（绿）
```
