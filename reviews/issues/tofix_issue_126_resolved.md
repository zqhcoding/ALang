# tofix_issue_126: DONE 收尾的簿记缺口

- **修复提交**: 36bf54b1
- **根因**: 协程完成路径没有清除 stdin 注册表；assist 完成时不唤醒 waiter；单线程清扫缺少 StdoutTeardown
- **修复**: 统一 FinishCoro 的记账逻辑，并把 cancel 注入 teardown 清单；stdin/stdout/resultWait/park 全部路径的遗留记录均已结清
- **开发方验证**: 守护测试 test_co_stdin_cancel_parked 与 test_co_stdin_cancel_parked_child 各连跑 3 轮全绿
- **审计方验收（2026-10-10）**: 两个守卫 ×3 模式全部通过，全量套件绿
