# tofix_issue_128: waitAny worker 上下文不安全

- **修复提交**: 77236e78+204089bd
- **根因**: waitAny 在 worker 线程内执行了主线程的泵体：裸迭代 readyQueue_ 造成数据竞争，且缺少 parkTeardown 排除。
- **修复**: worker 上下文中的 waitAny 改为停泊（park）等待（WaitAnyWorker/WaitAnyParkState/teardown），淘汰阻塞式泵。
- **开发方验证**: 守护 test_co_waitany_worker_parallel / park_cancel_teardown / park_undriven_completion ×3 轮绿
- **审计方验收（2026-10-10）**: 三个守卫 ×3 模式，全量套件绿
