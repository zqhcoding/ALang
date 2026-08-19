# Issue 0 — 字符串字面量作为接收者无法调用方法/访问属性 — 【tofix】

- **问题编号**: 0
- **分类**: 语法解析 bug（SPEC 语义偏离）
- **修复状态**: tofix（修复已合入，等待问题单报告者验收与回归测试）
- **修复日期**: 2026-08-18
- **修复提交**: （见本文件底部 commit 记录）

## 复现情况（修复前验证）

`tests/operators/test_literal_receiver_method.al`（守卫测试）失败：

```
al:1:12: warning: can not handle token: [Separator: .]
    result = "a,b,c".split(",")
```

`"abc".len`、`"abc".upper()`、`"a,b".split(",")`、`"aaa".replace("a","b")` 等
SPEC §9.6 文档化的字面量接收者形式全部解析失败。

## 根因

`lang/c/parser/parser.cc` `ParseCallAndAttribute()`：对「主表达式 → 后缀」的分派只覆盖了
identifier 与括号表达式路径。当主表达式是**字面量（字符串/数字）**、**字典**、**列表**时，
解析函数直接 `return expr`，不执行 `ParseCall`/`ParseSubscript`/`ParseAttribute` 后缀循环，
导致 `.`/`(`/`[` token 未被消费。

## 修复内容

重构 `ParseCallAndAttribute()`，统一后缀处理：无论主表达式来自 identifier、字典、列表还是
字面量（`ParsePrimary`），都进入同一个
`ParseCall → ParseSubscript → ParseAttribute` 循环（与 identifier 路径完全一致）。

```cpp
ExprPtr Parser::ParseCallAndAttribute() {
  ...
  if (expr == nullptr) return nullptr;
  ExprPtr call = expr;
  for (EVER) {
    SkipCommentTokens();
    call = ParseCall(call);
    call = ParseSubscript(call);
    ExprPtr attr = ParseAttribute(call);
    if (attr == call) return call;
    call = attr;
  }
}
```

注：该修复同时解决 Issue 1（字面量下标/切片后缀），二者同根因。

## 验证记录（修复后）

| 用例 | 结果 |
|------|------|
| `tests/operators/test_literal_receiver_method.al`（守卫测试） | PASS（`PASS: literal-receiver string methods`） |
| 最小复现 `"a,b,c".split(",")` + `result.len==3` | PASS，exit=0 |
| `"abc".len` / `"abc".upper()` / `"abc".trim()` / `"abc".find("w")` / `"abc".contains("b")` / `"abc".startsWith("a")` / `"abc".endsWith("c")` / `"abc".slice(0,2)` / `"a,b".split(",")` / `"aaa".replace("a","b")` | 全部 PASS |
| 回归：operators / basic / string / list / array / dict / set / control_flow / functions / class / exception / logging / module / gc / re / jit / error_lineno 各 категорий | 无新增失败 |

## 待报告者验收

- 请运行 `tests/operators/test_literal_receiver_method.al` 确认转正；
- 请按 SPEC §9.6 抽查字面量接收者各方法（replace/split/trim/upper/find/contains/startsWith/endsWith/slice/len）；
- 请运行完整测试套件回归，确认无新增失败。

## 报告者验收（2026-08-19）

- ✅ `tests/operators/test_literal_receiver_method.al` PASS（exit=0，`PASS: literal-receiver string methods`）
- ✅ 完整测试套件回归：主套件 408/409、SPEC 298/298、单元测试 46/46（唯一失败为 macOS VmRSS 误判的 mem_suite FAIL_LEAK，ASan 验证 0 泄漏）
- ✅ 状态更新：open → resolved