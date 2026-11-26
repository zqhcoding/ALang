# tofix_issue_85 — json 诊断的三项修复：错误无位置、尾随内容过宽、stringify 静默降级

- **来源**: issue_85_json_diag_trailing_stringify_20260923.md
- **根因**: cJSON 错误未带位置信息；parse 不检查尾随内容；stringify 对非序列化类型静默降级
- **修复**: decode 错误输出位置，顶层 stringify 改为严格模式（023bcac1）
- **验证**: tests/json/test_diag_fidelity.al 转正（三段断言全过）
- **验收**: 2026-09-27 蓝军验收通过，按 §3.2.1 流程重命名为 tofix_issue_85_resolved.md 并结案。
