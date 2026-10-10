# tofix_issue_131 — 取消停泊协程 GC 段错误残余

- **修复提交**: 见单内三孔+nursery
- **根因**: upvalue 链所有权三孔 + nursery/队列引用账目，取消停泊+低阈值压力 MarkProcessOne SIGSEGV
- **修复**: upvalue 三孔修复 + nursery 宽限 + 队列引用账目
- **红方验证**: tests/gc/test_gc_coro_cancel_frame_churn / test_gc_coro_rethrow_queue_ref + 全量套件五轮零失败
- **蓝军验收（2026-10-10）**: 双钉住测试 + 全量套件三轮绿
