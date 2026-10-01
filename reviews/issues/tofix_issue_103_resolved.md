# tofix_issue_103 — wg.wait([timeoutMs]) 超时形态

- **根因**: HandleWaitGroupMethod "wait" 分支完全不读 args——多余参数静默忽略，计数器非零时无限期停车
- **修复**: 超时解析 + WgWaitState 定时器停车（见 issue_103 修复记录：deadline 入状态、截断即到期、不 StopEventLoop 三个坑）+ 三处 teardown
- **验证**: tests/coroutine/test_co_wg_wait_timeout.al（12+ 轮并行 / 单 worker / stress 全绿）；SPEC §13.10 同步（wait([timeoutMs]) 行 + add 负值规则句）
- **蓝军验收（2026-10-01）**: 守卫 3 模式 ×3 全绿（到期/计时窗/零探测/提前唤醒/重停/参数校验/取消全过）；SPEC §13.10 逐句核实（TimeoutError/wait(0)/TypeError/ValueError 与实现一致）；验收补强守卫两个场景——并发等待者隔离（一个等待者超时 teardown 不破坏同 wg 姊妹等待者的 done() 唤醒）+ 超时后 wg 可复用与重复 wait(0) 探测，3 模式全绿。
- **状态**: resolved
