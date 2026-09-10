# Issue #14: 词法/解析错误消息质量——`warning:` 前缀的致命错误、`unexcepted` 拼写、误导性消息

- **分类**：错误信息质量（§26 错误格式一致性）
- **风险等级**：低
- **日期**：2026-09-09
- **状态**：resolved（2026-09-10 蓝军验收通过，见 tofix_issue_14_resolved.md）
- **发现阶段**：阶段 3（词法与语法解析专项）

## 现象与证据

阶段 3 测试中发现多处词法/解析错误消息问题。这些路径均**致命**（exit 1），但消息前缀/措辞与 §26 错误格式（`file:line:col: message` + caret）的严肃性不一致或存在拼写/误导：

1. **拼写错误 `unexcepted`**（应为 `unexpected`），共 2 处：
   - `lang/c/lexer/lexer.cc:426` — `"warning: unexcepted literal string format."`
   - `lang/c/lexer/lexer.cc:448` — `"warning: unexcepted end of file during scanning multiple lines string."`
   注：块注释/三引号未闭合消息（lexer.cc 其他分支）拼写正确（`unexpected end of file during scanning block comment`）——同类错误两种拼写。

2. **致命错误带 `warning:` 前缀**（exit 1 但自称 warning，混淆严重性判断/日志过滤）：
   - `lexer.cc:426`、`lexer.cc:448`（上两处，`ReportError` 后即 `exit(EXIT_FAILURE)`）
   - `lang/c/parser/parser.cc:2173` — `"warning: can not handle token: ..."`（ParseModule 失败路径，随后 exit/throw）
   - `lang/c/parser/parser.cc:1443/1452` — `"warning: invalid if statement, ..."`（如 `if = 5`，exit 1）
   - `lang/c/parser/parser.cc`（类定义路径）— `"warning: invalid class definition, expected '{'"`（如 `class B : A`，SPEC §7.9.1 继承为 `Child(Parent)` 圆括号形式；exit 1）。守卫：`tests/parser/test_malformed_colon_inherit.expected`。
   背景参考：commit 8935b45 已在 VM 异常层做过「drop 'error: ' markers」的分类清理，词法/解析层是漏网之鱼。

3. **误导性消息**：
   - `x = 1_000` → `NameError: not defined symbol: '_000'`——用户意图是数字分隔符，但消息毫无指向性（词法把 `1` 和标识符 `_000` 拆开，NameError 在运行期才爆发，且报的是「未定义变量」而非「数字里不能有 `_`」）。SPEC §2.1/§16.11 明确 `_` 只是标识符字符、数字字面量无分隔符——建议词法/编译期给出指导性错误（参考既有先例：snake_case 方法名拒绝时给出「use 'toString'」式引导、`.len()` 给出「'len' is a property」提示，均为 resolved issue #4/#5 确立的消息质量标准）。
   - `x = .5` → `can not handle token: [Separator: .]`（parser.cc:2173 兜底消息）——对「浮点不能以点开头」这一具体错误过于笼统，且带 `warning:` 前缀（见第 2 点）。

## 复现测试用例

- `tests/lexer/test_unclosed_string.expected` — 守卫刻意使用稳定子串 `end of file during scanning multiple lines string`（避开 `unexcepted` 拼写），拼写修复不影响守卫；
- `tests/lexer/test_dot_leading_float_reject.expected` — 固定当前消息 `can not handle token`（若本 issue 修复改为更具体消息，守卫按 tofix 流程同步更新）；
- `tests/parser/test_keyword_as_identifier.expected` — `invalid if statement` 路径。
- `tests/parser/test_malformed_colon_inherit.expected` — `invalid class definition` 路径。

## SPEC 引用

- §26 错误格式（file:line:col + caret + 退出码语义）
- §2.1（数字字面量形式）、§16.11（`_` 用途）

## 修复方案建议（供开发者合入）

1. 全局替换 `unexcepted` → `unexpected`（lexer.cc 2 处）。
2. 移除致命路径消息中的 `warning: ` 前缀（lexer.cc 2 处 + parser.cc 3 处），与 8935b45 的错误分类保持一致。
3. `1_000` 形态：`MatchDecimal` 遇到「数字后紧跟 `_`+数字」时报指导性错误 `invalid character '_' in numeric literal (numeric separators are not supported)`——在词法层拦截，避免演变成运行期 NameError。
4. `.5`：给出具体消息（如 `float literal cannot start with '.'`）。
5. 验收标准：涉及守卫按 tofix 流程同步 `.expected`；全套件无回归。

## 关联

- resolved 先例：issue #4（`.len()` 提示性错误）、issue #5（消息质量标准）
- 阶段 3 计划测试目标「非法字符」「错误消息明确性」
