# Issue 0 — 字符串字面量作为接收者无法调用方法/访问属性（解析失败）

- **问题编号**: 0
- **问题分类**: 语法解析bug（SPEC 语义偏离）
- **风险等级**: 高（SPEC 明确文档化的常用语法完全不可用，且报错为 warning 而非明确 error）
- **日期**: 2026-08-16
- **状态**: **resolved**（2026-08-19 蓝军验收通过；见 tofix_issue_0_resolved.md）

## SPEC 中预期行为引用

`A_LANG_SPECIFICATION.md` §9.6 字符串方法：

- §9.6.6 替换（line 3738）：
  ```al
  <: "aaa".replace("a", "b")      # "bbb"
  ```
- §9.6.7 分割（line 3746）：
  ```al
  result = "a,b,c".split(",")
  <: result[0]  # "a"
  ```

SPEC 明确将「字符串字面量直接后缀 `.method(args)`」作为合法语法示例。

## 实际实现源码证据

`lang/c/parser/parser.cc:300-347`（`ParsePrimary` 上层表达式解析函数）：

```cpp
// Try identifier (for names, calls, attributes)
expr = ParseIdentifier();
if (expr == nullptr) {
    expr = ParseDict();
    if (expr != nullptr) { return expr; }        // 直接返回，无后缀处理
    expr = ParseList(true);
    if (expr != nullptr) { return expr; }        // 直接返回，无后缀处理
    expr = ParsePrimary();                       // 字符串/数字字面量等
    return expr;                                 // 直接返回，无后缀处理
}
// 只有 identifier 路径执行后缀循环
for (EVER) {
    SkipCommentTokens();
    call = ParseCall(call);
    call = ParseSubscript(call);
    ExprPtr attr = ParseAttribute(call);
    ...
}
```

字面量（字符串/数字）、字典、列表作为主表达式时，返回前不执行 `ParseCall`/`ParseAttribute`/`ParseSubscript` 后缀处理。字符串字面量后的 `.` token 未被消费，产生 warning 且解析失败。

## 复现测试用例

**回归守卫测试**：`tests/operators/test_literal_receiver_method.al`（加入 tests/run.sh 套件，当前预期失败，修复后转正）。

相关规避用例（已改用变量接收者）：`tests/gc/test_rc_intrinsic_balance.al`。

最小复现（临时文件）：

```al
# t_min.al
result = "a,b,c".split(",")
assert(result.len == 3)
<: "PASS"
```

运行结果（`./output/bin/al t_min.al`）：

```
t_min.al:1:12: warning: can not handle token: [Separator: .]
    result = "a,b,c".split(",")
               ^
exit=1   # 断言失败 / 语句被丢弃
```

受影响全部形态（均失败）：
- `"abc".len`、`"abc".upper()`、`"abc".trim()`、`"abc".find("w")`、`"abc".contains("b")`
- `"abc".startsWith("a")`、`"abc".slice(0,2)`、`"a,b".split(",")`、`"aaa".replace("a","b")`

## 危害与现象

- SPEC §9.6 明确文档化的字符串字面量方法调用完全不可用；
- 报错为 **warning** 且后续断言静默失败（exit 1），而非清晰的语法错误定位；
- 变量接收者形式 `s = "a,b,c"; s.split(",")` 正常，属实现不一致。

## 备注

根因位于 parser 的「主表达式 → 后缀」分派逻辑，阶段 3（词法/语法专项）将系统审计同类问题（数字字面量后缀、字典/列表字面量后缀等）。