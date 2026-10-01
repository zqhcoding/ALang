# Issue #103 — [协程/中] wg.wait() 静默吞掉参数：wg.wait(ms) 无限期挂死

- **分类**: 协程同步原语（waitGroup，§13.10）
- **风险**: **中**（用户按同类 API 惯用法传超时参数——handle.wait/coScope.wait/channelSelect 均有超时形态——实现不校验、不报错、直接忽略，计数器非零时进程永久挂死）
- **日期**: 2026-09-28
- **状态**: resolved（2026-10-01 蓝军验收通过，`tofix_issue_103_resolved.md`）

## 现象

`wg.wait(300)`（计数器 > 0）：无 TypeError、无 ValueError、无超时——永久停车。
原 wait 分支根本不读 args。

## 修复（红方已实施）

- `wait([timeoutMs])`：到期未归零抛 `TimeoutError`（计时器唤醒，等待者与计数器不受影响）；
  `wait(0)` 非阻塞探测；非 int → TypeError；负值 → ValueError；>1 参 → TypeError。
- WgWaitState 停车状态 + 一次性定时器（dead-handshake 与 ChannelSelectState 同协议）；
  deadline 存状态而非 args（重派发重算 now+ms 会永不超时）；毫秒截断剩余 ≤0 一律按
  到期抛出（绝不无定时器停车——静默永久挂死的根源）；回调不再 StopEventLoop
  （CoroUnblock 自带 kick；残留 stopped 标志会让全 VM 定时器永久停摆）。
- FinishCoro / cancel 注入点 / 泵 DONE 清理三处同步 WgWaitTeardown。

## 复现测试

`tests/coroutine/test_wg_wait_timeout.al`（到期/wake-before-deadline/wait(0)/状态一致性/
动态重停/参数校验/带定时器取消，并行 + 单 worker + stress 三模式全绿）。
