# tofix_issue_129: cancel 窗口与原语守卫

- **修复提交**: 见单内 A/B/D
- **根因**: cancel 若落在 RUNNING→park 的同一时间片窗口内会丢失；mutex 持有者死亡后所有权不转移；wg.wait 在非协程上下文返回 nullptr；sc.wait 持锁期间驱动循环
- **修复**: 按单内 A/B/D 各项修复，并为 CoroBlock 增加空值守卫；C 项再验证后，以加固守卫收尾关闭
- **开发方验证**: 三个守卫用例 test_co_cancel_park_window_race / mutex_owner_fault_waiters / scope_run_during_wait
- **审计方验收（2026-10-10）**: 三个守卫各在 3 种模式下通过，共 9/9；全量套件绿
