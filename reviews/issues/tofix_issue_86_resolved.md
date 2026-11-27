# tofix_issue_86: str→int 的 atoi 一族解析过于宽松，并且会按隐式八进制解释（设计评审）

- **来源**: issue_86_design_str_int_atoi_lenient_20260923.md
- **根因**: 按前缀自适应选择进制的解析会容忍尾部多余的字符，也会容忍未知前缀
- **修复**: Owner 定案采用方案 (b)：int() 改为严格解析（3637ac4a），float() 按同一套契约实现（e63c705d）
- **验证**: tests/builtin/test_str_to_int_lenient_parse.al 按 strict 断言重写并转为通过；conversion_error_paths 维持 PASS
- **验收**: 2026-09-27 审计方验收通过（0755→755、12abc→ValueError），按 §3.2.1 的流程重命名为 tofix_issue_86_resolved.md，本单到此结束。
