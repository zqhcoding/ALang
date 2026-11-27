# tofix_issue_131: 取消停泊协程后的 GC 段错误残余问题

- **修复提交**: 见本单正文的 upvalue 三处所有权缺口修复与 nursery 处理
- **根因**: upvalue 链所有权有三处缺口，nursery 与队列的引用计数记录不准；取消停泊（park）协程并叠加低阈值压力时，MarkProcessOne 触发 SIGSEGV
- **修复**: 修复 upvalue 三处缺口，为 nursery 增加宽限，并核对队列的引用计数
- **开发方验证**: tests/gc/test_gc_coro_cancel_frame_churn / test_gc_coro_rethrow_queue_ref + 全量套件五轮零失败
- **审计方验收（2026-10-10）**: 两个固定回归测试 + 全量套件三轮绿
