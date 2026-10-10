# tofix_issue_125 — GC 未追踪 resultWaiters/assist 目标

- **修复提交**: 36bf54b1
- **根因**: mark 不追踪 resultWaiters 与 assist 在飞目标，sweep 无视 refcount 释放运行中帧
- **修复**: mark 追踪 resultWaiters、AssistDriveGuard 登记 inFlightDrives_、assist 目标可达性
- **红方验证**: 守护 test_co_mn_gc_result_waiters / test_co_mn_gc_assist_drive ×3 轮绿
- **蓝军验收（2026-10-10）**: 双守卫 ×3 模式 + 全量套件绿
