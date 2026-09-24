# tofix Issue #76: throw 后接容器字面量（list 裸 rethrow / dict 误报编译错误）

- **修复**: 2026-09-24
- **对应 issue**: `issue_76_throw_container_literal_parse_20260923.md`
- **状态**: tofix（待蓝军验收）

## 根因与修复

`Parser::ParseThrow` 的值解析守卫是
`type != TokenType_Separator && sp != LeftBrace && sp != RightBrace`。
`[`/`{` 在本词法器里就是 Separator（SpId_LeftBracket/SpId_LeftBrace），
第一个条件即被拦下——ParseExpr 根本没被调用（issue 中「list 形态经
ParseExpr 返回 nullptr」的猜测不成立，实际是入口守卫直接短路）：
list/dict 形态全部落入 `MakeThrowStmt(nullptr)` 裸重抛；dict 随后作为语句
块被二次误读出 `invalid type annotation`。

修复（`lang/c/parser/parser.cc` ParseThrow）：

1. 值表达式起点判定改为「非 Separator，或 Separator 属于
   `[`/`{`/`(` 三种表达式起始分隔符」——`[`/`{`/`(` 恢复为值起点。
2. 仅 `}`（以及 `;`、End 等非表达式起始 Separator）终止语句，保留
   `throw }` 裸重抛形态（`tests/SPEC/18_other/1_exception/3_rethrow/`
   的 `catch e { throw }` 同行形态实测不受影响）。
3. 增加与 `ParseYield` 相同的同行守卫：值必须与 `throw` 同行开始
   （phony `}` 的 lineStart=0 不等于任何真实行号，块尾裸 throw 安全）；
   SkipCommentTokens 先行，`throw  # comment` 形态不受影响。

## 守卫同步（tofix 流程内）

- `tests/exception/test_throw_container_literal.al`（RED 守卫）转正。
- `tests/error/test_throw_dict_literal_compile.al` + `.expected` 按单内
  预留的「修复后重写」授权改写为 GREEN：`throw {"k": 1}` 正常编译执行、
  payload 往返、typed/bare catch 双路径。

## 验证记录（红方）

- 上述两守卫全绿。
- 裸重抛回归面：test_rethrow_preserves_type / test_rethrow_preserves_exit_code /
  test_typed_catch_rethrow_span / SPEC rethrow 三态全绿。
