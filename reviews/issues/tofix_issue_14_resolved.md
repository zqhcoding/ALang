# tofix Issue #14: 词法/解析错误消息质量（warning 前缀/unexcepted/1_000/.5）

- **开发方修复**：2026-09-10
- **对应 issue**：`issue_14_lex_parse_message_quality_20260909.md`（低，错误信息质量）
- **状态**：tofix（待审计方验收）

## 修复内容

| 项 | 变更 | 文件 |
|---|---|---|
| `unexcepted` → `unexpected` | 多行字符串 EOF 致命消息修正拼写（另一处 literal-format 消息已在 #13 修复中顺带改写） | lexer.cc |
| 摘除致命路径 `warning:` 前缀 | issue 点名的 fatal 站点：lexer.cc 多行字符串 EOF（exit 1）、parser.cc ParseIf 条件/体开始（1443/1452）、ParseModule 回退分支（2173）、类定义 expected '{'（1392）；**同类别扩展 3 处**（超出 issue 点名清单，无守卫锁定，注释记录）：lexer.cc OpenFile「fail to open file.」、ReadLine「fail to read line.」×2 | lexer.cc、parser.cc |
| `1_000` 引导性错误 | `MatchDecimal` 遇「数字后 `_`」→ `invalid character '_' in numeric literal (numeric separators are not supported)`，经 #13 建立的 `NumericLitError::NumericSeparator` 通道词法期拦截（复用 `TokenType_InvalidString`），不再演变成运行期 NameError `'_000'` | literal.cc |
| `.5` 具体消息 | ParseModule 回退分支特判 Separator `.` → `float literal cannot start with '.'`（替换 `can not handle token: [Separator: .]`，同时去 warning 前缀） | parser.cc |

**有意不动**：parser.cc 其余 ~40 处 `warning:`（580+ 行起）多为非致命恢复路径（如重复 kwargs 提示），前缀语义准确，保持原状；同类的其余 fatal 站点（ParseIf expected '}'、class expected '}'/expected ')' 等 6 处）未被任何守卫锁定，issue 也未点名，记录为后续同类清理候选，不属本工单范围。

**守卫同步（tofix 流程）**：`test_dot_leading_float_reject.expected` 按新消息更新（`can not handle token` → `float literal cannot start with '.'`，issue 明示授权）；新增 `tests/lexer/test_numeric_separator_reject.al`(+`.expected`)。`test_unclosed_string.expected`（稳定子串 `end of file during scanning multiple lines string`）、`test_keyword_as_identifier.expected`（`invalid if statement`）、`test_malformed_colon_inherit.expected`（`invalid class definition`）不受影响，实测全过。

## 验证记录（macOS arm64 / Apple M4，2026-09-10）

1. `x = .5` → exit 1 + `float literal cannot start with '.'`（无 warning 前缀）。
2. `x = 1_000` → exit 1 + `invalid character '_' in numeric literal (numeric separators are not supported)`（词法期，caret 指向字面量）。
3. 未闭合多行字符串 → `unexpected end of file during scanning multiple lines string`（拼写修正 + 无前缀）；块注释/三引号 EOF 消息（原本拼写正确）不受影响。
4. 全套件 752 项 / 734 过 / 18 失败（= #13 状态 + 1 个新守卫生效后通过；剩余 = #12 RED + 11 个阶段 4 RED + 6 个 issue #24）。SPEC 349/349。
5. 教训记录：`.alc` 缓存对「编译成功、运行失败」的守卫会遮蔽二进制更新（NameError 类测试在旧二进制下编译成功，命中缓存，新词法行为不可见）；本次以清除 `tests/lexer/.alc`、`/tmp/.alc` 处理，与 AGENTS.md 缓存排障指引一致。
