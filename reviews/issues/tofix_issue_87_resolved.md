# tofix_issue_87 — json 整数的 1e15 阈值造成 int64 保真缺口（设计评审）

- **来源**: issue_87_design_json_int64_fidelity_20260923.md
- **根因**: cJSON 先用 strtod 解析，整数精度已经丢失；1e15 阈值规则只是对已经形成的结果做追认
- **修复**: 按原始数字文本保真实现（ccad1262），做法是用 marker 替换原文并做位置映射，属于结构性修复
- **验证**: tests/json/test_json_edge_cases.al 按新契约同步更新后全部通过；diag_fidelity 维持 PASS
- **验收**: 2026-09-27 蓝军验收通过。按 §3.2.1 的流程重命名为 tofix_issue_87_resolved.md，本单结束。
