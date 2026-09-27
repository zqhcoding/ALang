# tofix_issue_77 — catch e : function 解析拒绝

- **来源**: issue_77_catch_function_filter_reject_20260923.md
- **根因**: catch 类型名 token 集合不含 function 关键字
- **修复**: 接受 function 为过滤类型名（28ea6fe6）
- **验证**: tests/exception/test_catch_function_filter.al 转正（编译+匹配+可调用）
- **验收**: 2026-09-27 蓝军验收通过，按 §3.2.1 流程重命名为 tofix_issue_77_resolved.md 闭环。
