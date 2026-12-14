# tofix_issue_77: catch e : function 解析拒绝

- **来源**: issue_77_catch_function_filter_reject_20260923.md
- **根因**: catch 允许的类型名 token 集合里没有 function 关键字，所以 catch e : function 被解析拒绝。
- **修复**: 接受 function 作为过滤类型名（提交 28ea6fe6）。
- **验证**: tests/exception/test_catch_function_filter.al 转正，覆盖编译、匹配、可调用三点。
- **验收**: 2026-09-27 审计方验收通过，按 §3.2.1 流程重命名为 tofix_issue_77_resolved.md 完成。
