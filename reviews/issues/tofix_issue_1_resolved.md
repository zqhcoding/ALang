# Issue 1 — 字面量（数组/字典/字符串）后接下标/切片后缀被静默丢弃或报错 — 【tofix】

- **问题编号**: 1
- **分类**: 语法解析 bug（静默错误结果）
- **修复状态**: tofix（修复已合入，等待问题单报告者验收与回归测试）
- **修复日期**: 2026-08-18
- **修复提交**: （见本文件底部 commit 记录）

## 复现情况（修复前验证）

`tests/operators/test_literal_subscript.al`（守卫测试）失败：

- `[10,20,30][1]` → 静默返回整个列表 `[10,20,30]`（期望 `20`）
- `[10,20,30][0]+5` → 静默返回 `[10,20,30]`（期望 `15`）
- `{"k":1}["k"]` → 静默返回整个字典（期望 `1`）
- `[1,2,3][0:2]` → 解析失败 `warning: invalid list ending. unrecognized token: [Separator: :]`
- `"abcdef"[0]` → 返回整串（期望 `"a"`）

## 根因

同 Issue 0：`ParseCallAndAttribute()` 只对 identifier / 括号表达式执行
`ParseSubscript` 后缀循环；字典、列表、字面量主表达式直接返回，`[` 下标/切片 token
未被消费（静默丢弃或触发后续解析错误）。

## 修复内容

重构 `ParseCallAndAttribute()`，统一后缀处理：主表达式来自 identifier、字典、列表、
字面量均进入同一个 `ParseCall → ParseSubscript → ParseAttribute` 循环
（详见 `tofix_issue_0_resolved.md` 的修复描述）。

## 验证记录（修复后）

| 用例 | 结果 |
|------|------|
| `tests/operators/test_literal_subscript.al`（守卫测试） | PASS（`PASS: literal postfix subscript/slice`） |
| `[10,20,30][1]` | `20` |
| `[10,20,30][0]+5` | `15` |
| `{"k":1}["k"]` | `1` |
| `[1,2,3][0:2]` | `[1, 2]`（len==2） |
| `"abcdef"[0]` | `"a"` |
| `[1,2,3].len`、`"a,b".split(",")[1]`、`([1,2,3])[1]` | 正常 |
| 回归：operators / basic / string / list / array / dict 等 категорий | 无新增失败 |

## 备注（对问题单的回应）

- SPEC 对「字面量后缀下标」未显式示例，标记 spec-ambiguous。本修复使其与变量接收者
  行为一致（正确求值），符合 line 20「方括号 → 数组字面量和下标访问，同一 token 语法上应可组合」。
- 问题单提到的特例「`.al` 文件中 `[1]` 独立成行会被当作合法空表达式语句」属另一
  语义问题，与「字面量下标」无歧义冲突，本次未改动该行为。

## 待报告者验收

- 请运行 `tests/operators/test_literal_subscript.al` 确认转正；
- 请按问题单 5 个用例逐一复测（`[10,20,30][1]`、`[10,20,30][0]+5`、`{"k":1}["k"]`、
  `[1,2,3][0:2]`、`"abcdef"[0]`）；
- 请运行完整测试套件回归，确认无新增失败。

## 报告者验收（2026-08-19）

- ✅ `tests/operators/test_literal_subscript.al` PASS（exit=0，`PASS: literal postfix subscript/slice`）
- ✅ 完整测试套件回归：主套件 408/409、SPEC 298/298、单元测试 46/46（唯一失败为 macOS VmRSS 误判的 mem_suite FAIL_LEAK，ASan 验证 0 泄漏）
- ✅ 状态更新：open → resolved