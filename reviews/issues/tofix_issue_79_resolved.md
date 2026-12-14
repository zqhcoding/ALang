# tofix_issue_79: 未捕获报告格式漂移（RuntimeError laundering + 位置重复）

- **来源**: issue_79_uncaught_report_format_drift_20260923.md
- **根因**: 主协程 fault 包装对空 className 保底填入 RuntimeError，报告层丢失原始形态
- **修复**: 未捕获报告保留原始 ExceptionInfo 形态（d1e84ae0）；1d790b99 同步补固定行为的测试
- **验证**: tests/error/test_uncaught_exc_instance_format.al 按新契约匹配（无前缀+位置单次）；test_throw_error 基线用例收紧
- **验收**: 2026-09-27 审计方验收通过，按 §3.2.1 流程重命名为 tofix_issue_79_resolved.md 完成。
