# Issue #13: 尾点浮点字面量 `5.` 被静默误收，程序以错误语义继续运行（exit 0）

- **分类**：词法/解析静默误收
- **风险等级**：中（exit 0 + 语义静默偏差，非崩溃但违背「非法输入明确报错」）
- **日期**：2026-09-09
- **状态**：resolved（2026-09-10 审计方验收通过，见 tofix_issue_13_resolved.md）
- **发现阶段**：阶段 3（词法与语法解析专项，数字字面量测试）

## 现象

`x = 5.`（尾随点）不是 SPEC §2.2 定义的任何浮点形式（浮点形式为「数字.数字」「科学计数法」），但当前实现：

1. 词法产出 int `5` 加一个悬空的 Separator `.`（`MatchDecimal` 见 lexer.cc:144-153：点后不是数字时数字扫描立即终止，这个点转由分隔符通道产出）；
2. 解析器把悬空 `.` 拼到**下一行语句**上，仅向 stderr 打一条 warning（`expected identifier after '.'`，parser.cc:485，且行号指向下一行，误导定位）；
3. **进程以 exit 0 正常运行**，`x` 成为 int 5。程序以偏离源码字面意图的语义静默执行。

```
$ printf 'x = 5.\n<: x\n' | 源文件运行
x = 5.
<: x
→ stderr: file:2:1: expected identifier after '.'
→ stdout: 5
→ exit 0
```

## 复现测试用例

- `tests/lexer/test_trailing_dot_float_reject.al`（连同 `.expected`）— **当前预期失败（RED 守卫）**：期望 `EXIT_CODE=1` 且错误信息含 `invalid float literal`；当前 exit 0 不匹配。

## SPEC 引用

- §2.2 浮点数字面量：形式枚举中不存在尾点形式；§26 错误格式要求非法输入给出明确编译错误。
- 对比：`.5`（前导点）当前被拒绝（`can not handle token: [Separator: .]`，exit 1，见 tests/lexer/test_dot_leading_float_reject.expected）。两种「非规范点形式」一个拒绝、一个误收，行为自相矛盾。

## 源码证据

- `lang/c/lexer/literal.cc:137-170` `MatchDecimal`：`c == '.' && !has_dot` 时**仅当点后是数字**才消费（144-153）；点后非数字时把已扫描的 `5` 作为完整 int 返回，尾点留给 Separator 通道。词法层不会产出任何「尾点浮点」错误。
- `lang/c/parser/parser.cc:485` — 悬空 `.` 到达解析器后仅 `ReportError("expected identifier after '.'")`（warning 语气），错误恢复继续，最终 `exitOnParseError_` 未触发（该行在语句间恢复路径上）。

## 危害

- `5.` 与 `5.0` 一字之差而语义不同，且前者**静默通过**：数值代码中丢掉数字的笔误无法被发现。对一门把数值计算作为卖点的语言来说，这是危险的静默失败模式。

## 修复方案建议（供开发者合入）

1. 词法层（推荐）：`MatchDecimal` 检测「数字后紧跟 `.` 且 `.` 后不是数字/指数」时直接报错 `invalid float literal '<span>'`（file:line:col + caret，与 leading-zero 错误同形态，lexer.cc 报错路径现成）。
2. 或解析层：`ParseCallAndAttribute` 对「字面量后跟 Separator `.` 且下一 token 非标识符」报编译错误而非 warning 恢复。
3. 顺带：`parser.cc:485` 的悬空 `.` 恢复路径建议将行号修正到 `.` 所在行（当前报在下一语句行，误导）。
4. 验收标准：`test_trailing_dot_float_reject.al` 转正；`5.0`/`0.5`/`1e-3`/方法调用 `arr.len` 等正常点用法全套件无回归。

## 关联

- 阶段 3 计划测试目标「数字字面量边界」「畸形合法语法」
- 同族消息质量问题另见 issue #14
