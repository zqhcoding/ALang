# tofix_issue_103 — wg.wait([timeoutMs]) 超时形态

- **根因**: HandleWaitGroupMethod "wait" 分支完全不读 args——多余参数静默忽略，计数器非零时无限期停车
- **修复**: 超时解析 + WgWaitState 定时器停车（见 issue_103 修复记录：deadline 入状态、截断即到期、不 StopEventLoop 三个坑）+ 三处 teardown
- **验证**: tests/coroutine/test_wg_wait_timeout.al（12+ 轮并行 / 单 worker / stress 全绿）；SPEC §13.10 同步（wait([timeoutMs]) 行 + add 负值规则句）
- **验收**: 待蓝军回归
