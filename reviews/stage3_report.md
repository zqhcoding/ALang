# ALang 审计方测试 · 阶段 3 报告：词法与语法解析专项

- **日期**：2026-09-09
- **范围**：`lang/c/lexer/`（lexer/identifier/literal/comment/keyword/operator/separator/token）、`lang/c/parser/`（parser.cc 递归下降、字面量后缀链路，即 Issue 0/1 修复区域的系统回归）、编译期字面量常量路径、字符串比较延伸到的 VM 路径（`CompareSlots`）
- **真值标准**：`A_LANG_SPECIFICATION.md`（本次同步刷新：概述/§28.1 标识符 Unicode、§17.5 源文件编码、§16.1.4+§9.3 `\xNN` 转义）
- **基线**：2026-09-09 主套件 671 项（670 过 + 1 个既有 RED 守卫 readraw）；SPEC 346/346
- **阶段后**：主套件 707 项，701 过，6 失败（= 5 个本阶段新 RED 守卫 + 1 个既有 readraw RED）；SPEC 347/347；无崩溃性回归

## 1. 阶段总结

| 维度 | 数量 |
|---|---|
| 新增 issue（高/中/低） | 1 高 / 4 中 / 2 低（#9–#15） |
| 新增测试文件 | 46（tests/lexer/ 20 纯 token 层 + tests/parser/ 23 解析层 + tests/operators/ 2 + tests/SPEC/17 1） |
| RED 守卫（预期失败，待修复转正） | 5 |
| SPEC 刷新点 | 4（标识符 Unicode ×2 处、§17.5 新增、\xNN ×2 处） |
| SPEC 歧义/待定 | 3（见 §5） |

说明：`tests/lexer/` 与 `tests/parser/` 均为新目录，已同步登记进 `tests/run.sh` 与 `tests/run.ps1` 的类别表（原列表会静默跳过未登记目录）。目录切分原则：lexer 覆盖字符到 token 的一层（转义、字面量、注释、标识符、编码），parser 覆盖 token 到 AST 的一层（块结构、语句形态、优先级组合的语法合法性、畸形输入、递归深度）。

## 2. 缺陷清单（按风险降序）

| # | 风险 | 标题 | 根因位置 | 守卫用例（当前状态） |
|---|---|---|---|---|
| 11 | 高 | 解析器递归无深度上限，深度嵌套输入 SIGSEGV（括号 ≥8000/数组 ≥20000/块 ≥20000，Windows 1MB 栈下约 1000 即崩） | parser.cc 递归下降无深度计数 | tests/parser/test_deep_nesting_graceful.al（RED，期望 exit1+`nesting too deep`）+ test_deep_nesting_ok.al（正，500/100/100 层） |
| 12 | 中 | `\x00` 字面量连同后续字节被截断（常量路径 strlen）；`chr(0) == ""` 为 true（比较按 string_view(c_str()) 截断） | gc.h:725 `Intern(const char*)` + compiler.h Constant 无长度字段；vm.cc:1699 `CompareSlots`；同族 strcmp（list contains/sort） | tests/lexer/test_nul_byte_string.al（RED） |
| 13 | 中 | 尾点浮点 `5.` 被静默误收：warning + exit 0 + `x` 变 int 5（`.5` 反而被拒，两种非规范点形式行为矛盾） | literal.cc:144-153 MatchDecimal 点后非数字即截断；parser.cc:485 悬空 `.` warning 恢复 | tests/lexer/test_trailing_dot_float_reject.al（RED，期望 exit1+`invalid float literal`） |
| 9 | 中 | 标识符不支持 Unicode 字母（AGENTS.md 既有 TODO；SPEC 已按目标状态刷新为「支持」，实现待合入） | identifier.h:23 MatchName 仅支持 ASCII，导致 lexer.cc:349 报 unrecognized-character | tests/lexer/test_unicode_identifier.al（RED；含 `ifπ` 关键字边界风险与 caret 字节列问题） |
| 10 | 中 | 带 UTF-8 BOM 的源文件被拒（语言内 stdin/fs.readFile/stdlib 三处均剥 BOM，唯独源文件不剥；Windows 工具链默认产出 BOM） | lexer.cc:364 ReadLine 无前导剥离 | tests/lexer/test_utf8_bom.al（RED，字节级 EF BB BF + shebang 共存） |
| 14 | 低 | 错误消息质量：致命错误带 `warning:` 前缀（lexer.cc:426/448、parser.cc:1443/1452/2173）、`unexcepted` 拼写 ×2、`1_000` 被误报为误导性的 NameError、`.5` 消息笼统 | 见 issue 单逐条行号 | tests/lexer/test_dot_leading_float_reject.expected 等按现状固定 |
| 15 | 低 | SPEC §22「单行最大长度 4096（词法器限制）」与实现不符（getline 动态缓冲，无上限；5000 字符单行实测正常）。建议修 SPEC 而非实现 | lexer.cc ReadLine | tests/lexer/test_long_string_line.al（通过，固定事实行为） |

已核验为合规、写成正向守卫（非缺陷）的重点行为：int64 max 精确 + `[2^63, 2^64]` 二补码环绕（§2.1 明文）、>uint64 编译错误、前导零拒绝、`1e`→int+标识符恢复（§2.2）、`/*` 不嵌套、四引号=注释起点+悬空引号、`1<<2+3=32`（反 C，§15）、`==` 紧于 `&`、位运算 int-only、`--5`=两个一元负号、关键字前缀标识符、缩进无块语义（§17.2，dedent 不闭合 `{` 块）。

## 3. 测试用例集合（存放路径）

- `tests/lexer/`（20 个 `.al`，其中 11 个带 `.expected`）——纯 token 层：标识符规则、转义全表（11 合法 + `\xNN` 全域）、注释边界（不嵌套/三引号内联/`''` vs `'''`/未闭合 ×3）、数字边界（进制/int64 精确与环绕/科学计数法/前导零/越界）、字符串边界（多行/引号嵌套/UTF-8 透传/bytes 原始字节/5000 字符行/NUL RED）
- `tests/parser/`（23 个 `.al`，其中 13 个带 `.expected`）——token→AST 层：块与缩进（缩进无语义/空块/dedent 不闭合）、语句形态（换行不敏感/跨行构造/裸表达式语句/后缀链/嵌套集合字面量/类体形态/`:` 四用途）、畸形输入系列（7 形态全部干净报错）、深度嵌套（RED 守卫 + 正向伴随）
- `tests/operators/test_precedence_matrix.al` + `test_prec_eq_vs_bitand.al/.expected`：§15 优先级/结合性 100% 相邻层级判别矩阵
- `tests/SPEC/17_special_syntax/5_source_encoding/test_source_encoding.al`：§17.5 同步验证

## 4. SPEC 刷新记录（本阶段）

1. 概述「标识符命名规则」+ §28.1：Unicode 标识符由「不支持」改为「支持（UTF-8 字母，首字符亦可，关键字仍 ASCII；模块/目录名暂限 ASCII）」。此为项目所有者确认的结论：ASCII-only 是特性缺口而非设计意图，实现差距由 issue #9 跟踪
2. §17.5「源文件编码」（新增）：UTF-8、BOM 前导剥离、与 shebang 共存，实现由 issue #10 跟踪
3. §16.1.4 + §9.3：`\xNN` 转义补入文档（实现已有、测试已固定，原 SPEC 缺记载），并明示未列出转义（`\u`/`\0`）为编译错误

## 5. 遗留疑问 & SPEC 歧义点

1. **`&&`/`||` 返回值语义未定义**（实测：短路时返回左操作数的强制 bool，如 `0 && 9`→`false`、`3 || 7`→`true`；非短路时返回右操作数，如 `6 && 4`→`4`、`0 || 7`→`7`）。§4.5 只写了短路求值。已在 test_precedence_matrix.al 按现状固定；建议 SPEC §4.5 补一段返回值规则（或在阶段 6 运算符专项中一并定夺）。
2. **§15 表把 `|` 与 `&&`/`||` 同列「最低」**，但实现（与既有测试）是 `&&` 严格紧于 `||`、位运算紧于两者。表措辞有歧义，建议拆行标明。
3. **词法器 `:` 触发的 phony-`}` 缩进块机制**（token.h:60 `IsIndentBlockStart` 仅匹配 `:`、lexer.cc:234-278）在当前 C 风格 `{}` 语法下是休眠路径：若为历史遗留则建议清理，若为未来缩进语法预留则建议在 SPEC 标注。
4. **int 接收者无方法**（观察项，非缺陷）：`(1+2).toString()` 报 `TypeError: expected object or string slot for CallMethod, got: int`。SPEC 仅在 dict/set/list/str 上记载 `.toString()`，int 无方法与 SPEC 一致（转换走 `str()` intrinsic）；若未来想支持任意值 `.toString()` 属特性增强，记录备查。
5. **类继承语法差异提示**：SPEC §7.9 为 `class Child(Parent)`；`class Child : Parent` 被 fatal 拒绝（`invalid class definition`，exit 1，守卫 tests/parser/test_malformed_colon_inherit.expected）。消息 `warning:` 前缀归入 #14。

## 6. 下一步

阶段 3 完成判定对齐：优先级/结合性表 100% 相邻层级覆盖 ✅；非法输入全部明确报错（唯一崩溃形态已立高优 issue #11 并附守卫）✅；场景数 37 ≥ 15 ✅；缺陷全部立单并汇总 ✅。

建议进入阶段 4（类型系统与语义专项）。
