# tofix_issue_76: throw 容器字面量：list 编译为裸 rethrow / dict 误报注解错误

- **来源**: issue_76_throw_container_literal_parse_20260923.md
- **根因**: ParseThrow 排除 {/} 后，dict 被拆成代码块；带悬尾运算符或容器字面量的语句在语句边界被静默丢弃（3bac1d5f 将根因修复扩展到该形态）
- **修复**: 容器字面量按抛出值解析（75fe50a5），悬尾二元运算符报硬语法错误（3bac1d5f）
- **验证**: tests/exception/test_throw_container_literal.al 转正。tests/error/test_throw_dict_literal_compile.al 改为正向断言（PASS）
- **验收**: 2026-09-27 审计方验收通过。tests/parser/test_and_or_guiding_error 佐证同族问题，按 §3.2.1 流程重命名为 tofix_issue_76_resolved.md 闭环。
