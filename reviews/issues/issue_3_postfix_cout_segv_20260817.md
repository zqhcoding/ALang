# Issue 3: 后缀 `<:`（`expr <:`）触发编译器 SEGV

- **问题编号**: 3
- **问题分类**: 语法解析健壮性（非法输入导致段错误）
- **风险等级**: 高（非法语法「表达式后接 `<:`」会让编译器直接 SEGV 崩溃，而不是给出清晰的语法错误；`x <: "expr"` 这种形式还会在用户没有察觉的情况下产生错误语义）
- **日期**: 2026-08-17
- **状态**: resolved（2026-08-19 审计方验收通过；见 tofix_issue_3_resolved.md）

## SPEC 中预期行为引用

- `A_LANG_SPECIFICATION.md` §4.8.1 输出运算符（line 918-935）：`<:` 只定义了前缀形式（放在语句开头，如 `<: "hello"`）；
- SPEC 里不存在「表达式后接 `<:`」这种后缀形式（`x <:`）。

SPEC 没有定义后缀 `<:`，所以它是非法语法。预期的行为是：非法语法要输出明确的 error 并退出，而不是 SEGV。

## 实际实现源码证据

`lang/c/parser/parser.cc:1959` 的 `ParseStdCinCout` 只匹配前缀的 `<:`：

```cpp
StmtPtr Parser::ParseStdCinCout() {
  if (StmtPattern::StdCinCoutPattern::Match(CurrentToken())) {
    RemoveToken();  // >: or <:
    ExprConstPtr value = ParseExpr();
    if (isStdCin) {
      return MakeStdCinStmt(value);
    } else {
      return MakeStdCoutStmt(value);   // value 可能为 null
    }
  }
}
```

触发链（`x <:`，或者 `<:` 后面没有表达式）：

1. `ParseExpr()` 解析 `x` 之后，`<:` token 还留在 token 流里；
2. 下一轮 `ParseStmts` 中 `ParseStdCinCout` 匹配到 `<:`，`RemoveToken()` 之后 `ParseExpr()` 返回 null（后面没有表达式了）；
3. `MakeStdCoutStmt(nullptr)` 生成一个 `value = nullptr` 的 `StmtType_StdCout` 节点；
4. 编译器 `CompileStdCout`（`compiler.cc:4017`）对 null 调用 `CallExprHandler(stdoutVal)`，也就是 `exprHandlers_[null]`，`std::unordered_map::operator[]` 用 null 作 key 去 emplace，于是 SEGV。ASan 栈停在 `__hash_table::__emplace_unique_key_args`，key=0x0。

## 修复方案（附补丁，审计方验证过）

`ParseStdCinCout` 在 `ParseExpr()` 返回 null 时报告明确错误并退出：

```diff
--- a/lang/c/parser/parser.cc
+++ b/lang/c/parser/parser.cc
@@ StmtPtr Parser::ParseStdCinCout() {
   if (StmtPattern::StdCinCoutPattern::Match(CurrentToken())) {
     const bool isStdCin = StmtPattern::StdCinCoutPattern::MatchStdCin(CurrentToken());
     RemoveToken();  // >: or <:
     ExprConstPtr value = ParseExpr();
+    if (value == nullptr) {
+      std::stringstream ss;
+      ss << "error: expected expression after '" << (isStdCin ? ">:" : "<:") << "'";
+      ReportError(ss.str());
+      exit(EXIT_FAILURE);
+    }
     if (isStdCin) {
       return MakeStdCinStmt(value);
     } else {
```

（审计方已验证此补丁：`x <:`、`<:` 空表达式均报清晰 error exit=1；前缀 `<: 42` 正常。实现已回退，待开发者合入。）

## 复现测试用例

回归守卫测试：`tests/error/test_postfix_cout_reject.al`（+ `.expected`，已加入 tests/run.sh 套件。当前因为 SEGV 失败，开发者修复之后转为通过）。

最小复现（临时文件）：

```al
# postfix_cout.al（当前 SEGV，exit 139）
function inner(n) {
  x = n
  x <:
}
inner(1)
```

受影响的写法都会 SEGV：

| 用例 | 当前行为 |
|------|----------|
| `x <:`（函数内） | SEGV |
| `<:`（语句开头、无表达式） | SEGV |
| `type(x).name <:` | SEGV |
| `x <: "expr"`（有右操作数） | exit=0 但语义错误（`<:` 未输出 x） |

## 危害与现象

- 非法语法会让编译器段错误（exit 139），而不是给出清晰的语法错误；
- `x <: "expr"` 这种形式会在用户没有察觉的情况下产生错误语义；
- 任何用户在函数或顶层误写成后缀 `<:` 就能触发崩溃。

## 备注

- 报错位置有偏移（指向后面的 `<:` 或 `}`），这是次要问题；核心是消除 SEGV。
- 审计方已按用户指示回退了全部实现改动；修复补丁见上文，供开发者合入。