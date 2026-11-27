# tofix_issue_125: GC 未追踪 resultWaiters/assist 目标

- **修复提交**: 36bf54b1
- **根因**: mark 阶段不追踪 resultWaiters 与 assist 在飞（已发起、未完成）的目标，sweep 阶段不顾 refcount 直接释放运行中的帧
- **修复**: mark 追踪 resultWaiters；AssistDriveGuard 登记 inFlightDrives_；补齐 assist 目标的可达性追踪
- **开发方验证**: 守护用例 test_co_mn_gc_result_waiters / test_co_mn_gc_assist_drive 连跑 3 轮全部通过
- **审计方验收（2026-10-10）**: 双守卫在 3 种模式下全部通过，全量套件也全部通过
