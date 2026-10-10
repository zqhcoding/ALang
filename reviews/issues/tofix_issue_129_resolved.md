# tofix_issue_129 — cancel 窗口与原语守卫

- **修复提交**: 见单内 A/B/D
- **根因**: cancel 落于 RUNNING→park 同切片窗口丢失；mutex 死主不转移；wg.wait 非 coroutine 上下文 nullptr；sc.wait 持锁驱动
- **修复**: A/B/D 修复 + CoroBlock 空守卫；C 再验证后以加固守卫闭环
- **红方验证**: 三守护 test_co_cancel_park_window_race / mutex_owner_fault_waiters / scope_run_during_wait
- **蓝军验收（2026-10-10）**: 三守卫 ×3 模式 9/9 + 全量套件绿
