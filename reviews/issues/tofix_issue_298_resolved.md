# tofix_issue_298 — 协程 cancel × stdout 唤醒搁浅（已闭环）

- **状态**: resolved（2026-11-20 修复合入主干并通过验收）
- **登记日期**: 2026-11-19
- **关联**: `issue_298_stdout_cancel_wake_strand_20261119.md`；
  守卫 `tests/pty/test_stdout_cancel_wakeup.al`（fixture
  `tests/pty/stdout_churn_app.al`）

## 定案

cancel × stdout 写竞争下的 quiescent 楔死（watchdog 30s 强制终止，蒸馏形态
release 10/10 复现）由两个死亡清理契约缺口构成：

1. `StdoutTeardown` 移除 buffer 注册表与所有权，但不移除
   `stdoutLockWaiters_`；死于锁等待态的协程仍留在队列里；
2. `WakeNextStdoutWaiter` 弹出队首后忽略 `CoroUnblock` 的拒绝：已死的队首
   消费掉了 release 发出的唤醒，队列后方的 waiter 永久 WAITING。

两者违反 `FinishCoro` 注释明示的「死 frame 不得在任何原语持有 waiter
条目（交给死 waiter 的唤醒被拒绝而静默丢失）」契约。

## 修复内容

- `StdoutTeardown` 补 `EraseStdoutLockWaiter(hf)`；
- `WakeNextStdoutWaiter` 改为弹出直到唤醒被接受（拒绝目标继续走队列）。

## 复验记录

- 修复后蒸馏全形态（churn/cancel_fast/cancel_mixed/cancel_storm）1-2s
  干净退出（12/12），没有 watchdog 强制终止；
- 守卫 `tests/pty/test_stdout_cancel_wakeup.al`（pty + 背压两阶段读取 +
  预算 kill 保护）release 三轮绿 + ASan HEAD 绿 + `--only pty` 四轮绿；
- 修复前 RED 证据：预修复 release 二进制蒸馏形态 10/10 watchdog SIGABRT
  （dump 显示 main WAITING + `parkedWriters=0` + 事件循环无 armed）；
- 修正记录：此前推断的「StopEventLoop 闩锁残余状态」其实是 harness 缺陷造成的
  假象（`pty.poll()` 被按退出码误用，契约是运行中=true），已在主票据标注撤销。

## 遗留

无独立的遗留问题；`stdoutBackoffArmed_` 零进度退避与 dismiss 的组合窗口在
守卫与蒸馏形态下均未复现异常，保持现状（该路径有自身的 re-arm 复核）。
