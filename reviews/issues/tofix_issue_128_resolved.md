# tofix_issue_128 — waitAny worker 上下文不安全

- **修复提交**: 77236e78+204089bd
- **根因**: waitAny 在 worker 内执行主线程泵体：裸迭代 readyQueue_ 数据竞争 + 缺 parkTeardown 排除
- **修复**: worker 上下文 waitAny 停泊化（WaitAnyWorker/WaitAnyParkState/teardown），阻塞泵淘汰
- **红方验证**: 守护 test_co_waitany_worker_parallel / park_cancel_teardown / park_undriven_completion ×3 轮绿
- **蓝军验收（2026-10-10）**: 三守卫 ×3 模式 + 全量套件绿
