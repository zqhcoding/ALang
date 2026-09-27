# tofix_issue_86 — str→int atoi 族宽松解析 + 隐式八进制（设计评审）

- **来源**: issue_86_design_str_int_atoi_lenient_20260923.md
- **根因**: 前缀自适应解析容忍尾部垃圾与未知前缀
- **修复**: Owner 定案方案 (b)：int() 严格解析（3637ac4a），float() 镜像同一契约（e63c705d）
- **验证**: tests/builtin/test_str_to_int_lenient_parse.al 重写为 strict 断言转正；conversion_error_paths 维持 PASS
- **验收**: 2026-09-27 蓝军验收通过（0755→755、12abc→ValueError），按 §3.2.1 流程重命名为 tofix_issue_86_resolved.md 闭环。
