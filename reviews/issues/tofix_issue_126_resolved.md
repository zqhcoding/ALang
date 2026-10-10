# tofix_issue_126 — DONE 收尾记账缺口

- **修复提交**: 36bf54b1
- **根因**: 完成路径 stdin 注册表不清除、assist 完成不唤醒 waiter、单线程清扫缺 StdoutTeardown
- **修复**: 统一 FinishCoro 记账 + cancel 注入 teardown 清单，stdin/stdout/resultWait/park 全路径清账
- **红方验证**: 守护 test_co_stdin_cancel_parked(_child) ×3 轮绿
- **蓝军验收（2026-10-10）**: 双守卫 ×3 模式 + 全量套件绿
