# Issue 3 — 后缀 `<:`（`expr <:`）触发编译器 SEGV — 【tofix】

- **问题编号**: 3
- **分类**: 语法解析健壮性（非法输入导致段错误）
- **修复状态**: tofix（修复已合入，等待问题单报告者验收与回归测试）
- **修复日期**: 2026-08-18
- **修复提交**: （见本文件底部 commit 记录）

## 复现情况（修复前验证）

| 用例 | 修复前行为 |
|------|-----------|
| `tests/error/test_postfix_cout_reject.al`（守卫测试） | ASan 报告 `access-violation on unknown address`（SEGV 等价，崩溃在 std::_Fnv1a_append_bytes / CompileStdCout / CallExprHandler） |
| `x <:`（函数内 / 顶层） | SEGV |
| `<:`（语句开头、无表达式） | SEGV |
| `type(x).name <:` | SEGV |
| 前缀 `<: 42` | 正常输出 |

## 根因

`lang/c/parser/parser.cc` `ParseStdCinCout()` 只匹配**前缀** `<:`：

1. `ParseExpr()` 解析 `x` 后，`<:` token 残留；
2. 下一轮 `ParseStmts` 中 `ParseStdCinCout` 匹配 `<:`，`RemoveToken()` 后 `ParseExpr()` 返回 **null**；
3. `MakeStdCoutStmt(nullptr)` 生成 `value = nullptr` 的 `StmtType_StdCout` 节点；
4. 编译器 `CompileStdCout` 对 null 调用 `CallExprHandler(stdoutVal)` → `exprHandlers_[null]` → `std::unordered_map::operator[]` 用 null key emplace → **SEGV**。

## 修复内容

按问题单附带的蓝军补丁合入 `ParseStdCinCout()`：在 `ParseExpr()` 返回 null 时报告清晰错误并退出：

```cpp
StmtPtr Parser::ParseStdCinCout() {
  if (StmtPattern::StdCinCoutPattern::Match(CurrentToken())) {
    const bool isStdCin = StmtPattern::StdCinCoutPattern::MatchStdCin(CurrentToken());
    RemoveToken();  // >: or <:
    ExprConstPtr value = ParseExpr();
    if (value == nullptr) {
      std::stringstream ss;
      ss << "error: expected expression after '" << (isStdCin ? ">:" : "<:") << "'";
      ReportError(ss.str());
      exit(EXIT_FAILURE);
    }
    ...
  }
}
```

## 验证记录（修复后）

| 用例 | 修复后行为 |
|------|-----------|
| `tests/error/test_postfix_cout_reject.al`（守卫测试） | exit=1，输出 `file:17:3: error: expected expression after '<:'`，与 `.expected`（EXIT_CODE=1 + 该消息）匹配，不再 SEGV |
| `x <:`（顶层最小复现） | exit=1，清晰错误 |
| `type(x).name <:` | exit=1，清晰错误 |
| 前缀 `<: 42` | 正常输出 `42` |

## 待报告者验收

- 请运行 `tests/error/test_postfix_cout_reject.al` 确认不再 SEGV（exit=1 + 清晰错误）；
- 请确认问题单中所有受影响形态（`x <:`、`<:`、`type(x).name <:`、`x <: "expr"`）不再崩溃；
- 请运行完整测试套件回归，确认无新增失败。

## 报告者验收（2026-08-19）

- ✅ `tests/error/test_postfix_cout_reject.al` exit=1，输出 `error: expected expression after '<:'` 匹配 `.expected`，不再 SEGV（修复前 exit=139）
- ✅ 受影响形态 `x <:`、`<:`、`type(x).name <:` 均 exit=1 清晰错误；前缀 `<: 42` 正常
- ✅ 完整测试套件回归：主套件 408/409、SPEC 298/298、单元测试 46/46
- ✅ 状态更新：open → resolved