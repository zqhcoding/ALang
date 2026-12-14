# tofix_issue_83: and/or 非运算符且报错不提示正确写法

- **来源**: issue_83_and_or_keyword_guiding_error_20260923.md
- **根因**: 词法上 and/or 是普通标识符；语句级回退路径对此没有特判，报错信息也不提示应改用 &&
- **修复**: 改为带正确写法提示的错误 'and' is not an operator; use '&&'（490ec28a）
- **验证**: tests/parser/test_and_or_guiding_error.al 按 .expected 精确命中（EXIT_CODE=1）
- **验收**: 2026-09-27 审计方验收通过，按 §3.2.1 流程重命名为 tofix_issue_83_resolved.md 并关闭。
