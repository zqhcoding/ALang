# tofix_issue_84: eval 编译失败静默返回 void

- **来源**: issue_84_eval_compile_fail_silent_void_20260923.md
- **根因**: 真根因：行尾悬空的运算符使解析器静默丢语句，eval 编译空模块
- **修复**: 解析器十个优先级层级对行尾悬空运算符报硬错误（3bac1d5f）+ eval/exec 编译失败抛可捕获 RuntimeError（eval:/exec: 前缀）+ SPEC §18.6 同步（4c60939e）
- **验证**: tests/builtin/test_eval_syntax_error_silent.al 重写后全 PASS（eval/exec/运行期三段）
- **验收**: 2026-09-27 审计方验收通过（开发方定案：可捕获 RuntimeError 形态），按 §3.2.1 流程重命名为 tofix_issue_84_resolved.md 闭环。
