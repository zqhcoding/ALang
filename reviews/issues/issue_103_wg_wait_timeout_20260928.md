# Issue #103: [协程/中] wg.wait() 静默忽略参数：wg.wait(ms) 无限期挂死

- 分类: 协程同步原语（waitGroup，§13.10）
- 风险: 中（用户按同类 API 的惯用法传入超时参数，handle.wait、coScope.wait、channelSelect 都有超时参数形态，而实现不校验、不报错、直接忽略，计数器非零时进程永久挂死）
- 日期: 2026-09-28
- 状态: resolved（2026-10-01 审计方验收通过，`tofix_issue_103_resolved.md`）

## 现象

`wg.wait(300)` 在计数器 > 0 时的表现：没有 TypeError，没有 ValueError，也不会超时，协程永久挂起。原来的 wait 分支完全不读取 args。

## 修复（开发方已实施）

- `wait([timeoutMs])`：到期时计数器未归零则抛 `TimeoutError`（由计时器唤醒，等待者与计数器不受影响）；`wait(0)` 为非阻塞探测；参数非 int 时抛 TypeError；负值抛 ValueError；传入超过 1 个参数抛 TypeError。
- WgWaitState 挂起状态加一次性定时器（与 dead-handshake 和 ChannelSelectState 使用同一协议）；deadline 保存在状态对象中而不是 args 中，重派发时重新计算 now+ms 会导致永不超时；毫秒截断后剩余时间 ≤0 时一律按到期抛出，绝不允许在没有定时器的情况下挂起，这正是此前静默永久挂死的根源；回调不再调用 StopEventLoop，CoroUnblock 自带 kick（唤醒事件循环），残留的 stopped 标志会让整个虚拟机（VM）的定时器永久停摆。
- 在 FinishCoro、cancel 注入点、事件泵 DONE 清理这三处同步调用 WgWaitTeardown。

## 复现测试

`tests/coroutine/test_wg_wait_timeout.al`：覆盖到期、wake-before-deadline、wait(0)、状态一致性、动态重停、参数校验、带定时器取消这些用例，并行、单 worker、stress（反复加压运行）三种模式全部通过。
