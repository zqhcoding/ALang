# tofix_issue_78: SPEC §18.1.5 规则 6 过期（finally 内 return 丢弃异常的行为已实现）

- **来源**: issue_78_spec_finally_return_swallow_stale_20260923.md
- **根因**: SPEC 的 TODO 标记没有随实现刷新
- **修复**: SPEC 规则 6 定案为已实现语义，并完成文档更新（4c60939e）
- **验证**: tests/exception/test_finally_edge_cases.al case 5 的既有固定测试维持 PASS
- **验收**: 2026-09-27 审计方验收通过（实现未动），按 §3.2.1 流程重命名为 tofix_issue_78_resolved.md 结案。
