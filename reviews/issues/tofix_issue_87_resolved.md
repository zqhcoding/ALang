# tofix_issue_87 — json 整数 1e15 阈值致 int64 保真缺口（设计评审）

- **来源**: issue_87_design_json_int64_fidelity_20260923.md
- **根因**: cJSON strtod 先行丢精度，阈值规则是对既成事实的追认
- **修复**: 原始数字文本保真：marker 替换 + 位置映射的结构性修复（ccad1262）
- **验证**: tests/json/test_json_edge_cases.al 按新契约同步全过；diag_fidelity 维持 PASS
- **验收**: 2026-09-27 蓝军验收通过，按 §3.2.1 流程重命名为 tofix_issue_87_resolved.md 闭环。
