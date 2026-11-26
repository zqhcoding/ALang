# tofix_issue_265 — dict 字面量冒号后换行被缩进机制误捕获，dedent 注入伪 `}` 产生误导 token 错误

- **状态**: tofix（2026-11-05 修复落树，待蓝军验收）
- **登记日期**: 2026-11-05
- **关联**: `issue_265_parser_dict_newline_after_colon_20261105.md`；守卫
  `tests/parser/test_dict_newline_after_colon.al`（原挂 .expected 预期红，
  由并行会话 c15b6523 入库；本修复删除 .expected 转绿）

## 根因（审查修正工单初判）

工单根因方向为「词法器把 `{}` 内换行按语句分隔符处理 / 解析器恢复路径走错」，
不成立。真因在词法器缩进机制：

- `IsIndentBlockStart()`（token.h）把行尾 `:` 一律识别为 Python 风格缩进块
  起始（为 `function f():` 换行体设计，`supportIndent_` 常开）；
- 字典键值冒号 `{"k":` 被误捕获进缩进栈，后续 dedent（dedent token，即缩进结束标记）在语句层注入
  `}[PHONY]` 伪 token；
- 解析器在 dict 值位置吃到伪 `}` 后状态错乱，直到闭合的 `}` 才报
  `can not handle token: [Separator: }}`，报错位置远离真实根因。

`[]`/`()` 与 `{}` 内逗号后换行不经过缩进块判定，故均正常，与工单的对照记录吻合。

## 修复

`lang/c/lexer/lexer.h` + `lexer.cc`：

1. Lexer 增设 `bracketDepth_`：在 `Tokens()` 的输出点对 `(` `[` `{` 递增计数、
   `)` `]` `}` 递减计数；`}[PHONY]` 伪 token 不计数；注释/字符串/插值中的
   花括号不经过 token 流输出点，天然不计入。
2. `HandleNewLineIndent()` 在 `bracketDepth_ > 0` 时按纯布局处理并直接返回：括号未
   闭合前不做缩进出栈、不注入伪 token。行尾冒号的缩进块判定因此对
   dict/调用/嵌套字面量内部失效，仅在语句层（括号全闭）生效。

SPEC_zh/en §4.11.7 同步补条款：括号内换行为纯布局（不触发缩进/伪 token）。

## 验证

- 守卫直跑：`tests/parser/test_dict_newline_after_colon.al` rc=1 → **0**；
  /tmp 四形态探针（冒号后、逗号后、嵌套 dict 冒号后、列表对照）rc=0。
- 聚焦套件：parser 26/26 × 2 轮；basic/control_flow/functions/class/
  type_annot 双轮全绿；lsp/repl/json 双轮全绿（对 lexer 改动的波及范围做回归）。
- C++ UT：tests/ut/lexer（scientific-notation）本地构建运行通过。
- clang-format 两文件 clean。

## 遗留

- 工单次要项「报错位置应指向真实现场」：伪 token 注入源已消除，本形态
  不再产生误导错误；其他形态的报错定位质量不在此单范围。
