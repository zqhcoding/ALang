# tofix Issue #13: 尾点浮点 `5.` 词法期拒绝（invalid float literal）

- **开发方修复**：2026-09-10
- **对应 issue**：`issue_13_trailing_dot_float_misaccept_20260909.md`（中，词法/解析静默误收）
- **状态**：tofix（待审计方验收）

## 根因

`MatchDecimal`（lang/c/lexer/literal.cc）遇到「数字后接 `.` 且 `.` 后不是数字」时，把已扫数字作为 int 返回，尾点留给分隔符通道；解析器（parser.cc ParseAttribute）对悬空 `.` 仅 warning 恢复。结果是程序以偏离源码字面意图的语义静默运行到 exit 0（`x = 5.` 得 int 5）。

## 修复内容（词法层报错；错误通道新建；所有者已确认采用严格规则）

| 文件 | 变更 |
|---|---|
| `lang/c/lexer/literal.cc` | ① 新增 `NumericLitError{Kind, spanLen}` 出参通道（MatchDecimal 没有 filename/line 上下文，不能直接 ReportError；Kind 预留 NumericSeparator，供 issue #14 的 `1_000` 使用）② `MatchDecimal` 在两处返回点检测「已扫数字 + `.` + 非数字后继」，命中即置 `TrailingDot`（span 含尾点）③ `FindLiteral` 映射为 `TokenType_InvalidString` 令牌，并写 `token.name = "invalid float literal '<span>'"`（现成消息，经 GetLiteral 报告） |
| `lang/c/lexer/lexer.cc` | `GetLiteral` 的 InvalidString 分支改为优先报告 token 自带消息。原硬编码的 `warning: unexcepted literal string format.` 是死分支消息，顺带修正拼写与前缀（与 #14 同向） |

严格规则语义（已批准）：`5.`、`1.2.3`（第二点）、`5.e3`、`5.toString()` 一律编译报错 `invalid float literal`。该形态没有合法用途（int 字面量没有属性/方法），诊断从运行期 TypeError 提前到编译期。`.5`（前导点）不经 MatchDecimal，其消息改进归 issue #14。

## 验证记录（macOS arm64 / Apple M4，2026-09-10）

1. 守卫转正：`tests/lexer/test_trailing_dot_float_reject.al` → exit 1 + `invalid float literal '5.'` + caret 指向字面量起始，匹配 .expected。
2. 正常点用法回归：`5.0`/`0.5`/`1e-3` 求值正确；`a.len`/`a[0]`/`a.slice(0,2)` 属性与下标链不受影响；全套件 751/732/19（守卫转正，其余不变）。
3. UT 同步（tofix 流程，已批准的语义变更点）：`tests/ut/lexer/test_lexer_scientific.cc` 原断言 `1.toString()`/`1.` 旧 span（int len 1），更新为 `TestTrailingDotRejected`（三种形态必须产出 `TokenType_InvalidString` + `invalid float literal` 消息）；科学计数法主断言（1e18/1.5e-3/0x1E 等）保持不变、全部通过。
