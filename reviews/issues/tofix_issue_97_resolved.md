# tofix_issue_97 — wg.add() 负 delta 跌破 0 静默接受

- **根因**: HandleWaitGroupMethod "add" 分支 counter += delta 无负值检查（done() 有、add 没有）
- **修复**: add 前 delta < 0 && counter + delta < 0 抛 ValueError（与 Go Add panic 声明一致、与 done 对称）；跨零唤醒路径（正 → 0）不受影响
- **验证**: tests/coroutine/test_wg_add_negative.al（-1/-5 拒绝、拒绝后计数器状态不变、跨零合法路径仍唤醒）；test_waitgroup_misuse.al 的旧 "negative counter tolerated" 断言改为断言抛 ValueError（该用例原断言与 SPEC 13.10 Go 一致性矛盾，随实现修正同步）
- **验收**: 待蓝军回归
