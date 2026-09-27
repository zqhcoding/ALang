# tofix_issue_78 — SPEC §18.1.5 规则 6 过期（finally-return 吞异常已实现）

- **来源**: issue_78_spec_finally_return_swallow_stale_20260923.md
- **根因**: SPEC TODO 标记未随实现刷新
- **修复**: SPEC 规则 6 定案为已实现语义并文档化（4c60939e）
- **验证**: tests/exception/test_finally_edge_cases.al case 5 既有钉测维持 PASS
- **验收**: 2026-09-27 蓝军验收通过（实现未动），按 §3.2.1 流程重命名为 tofix_issue_78_resolved.md 闭环。
