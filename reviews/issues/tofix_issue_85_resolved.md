# tofix_issue_85 — json 诊断三合一（无位置/尾随宽松/stringify 降级）

- **来源**: issue_85_json_diag_trailing_stringify_20260923.md
- **根因**: cJSON 错误未透传位置；parse 不检查尾随；stringify 对非序列化类型静默降级
- **修复**: decode 错误带位置 + 顶层 stringify 严格（023bcac1）
- **验证**: tests/json/test_diag_fidelity.al 转正（三段断言全过）
- **验收**: 2026-09-27 蓝军验收通过，按 §3.2.1 流程重命名为 tofix_issue_85_resolved.md 闭环。
