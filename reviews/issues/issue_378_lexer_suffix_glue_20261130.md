# Issue #378: [lexer·高] 数字紧贴冒号后缀胶水：`5:str` 值变字符串、`5:bool` 变 false、`5:list` 远处 TypeError

- **分类**: 词法（字面量类型匹配）
- **风险**: 高（值类型静默改变；错误在远离源码处爆发）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-02，提交 `360785f6`）

## 现象

`StartsWithLiteralType` 用 `strstr(literal, "str") == literal` 前缀匹配、无词边界；`:` 紧贴数字即触发。`x = 5:str` → 常量字符串 "5"；`x = 5:bool` → `(value == "true")` 为 false；`x = 5:float` → 5.0；`x = 5:int` → 注解静默消失（空格形式 `5 : int` 正常）；`x = 5:list` → 坏常量在运行时报 "unexpected constant type"。连锁：`{1:intValue}` 重词法为块、三元 `c ? 1 :intVar` 报错、切片 `arr[1:intIdx]` 误导性报错；与 `RejectCallArgAnnotation`（`f(5 : int)` 拒绝）不一致——`f(5:int)` 静默通过。

## 影响

冒号紧贴的合法表达式（三元/切片/注解）被改写为字面量类型匹配。

## 修复方向

胶水判定加词边界（冒号后第一个字符必须是类型名首字母且其后是边界符），或干脆限定 `: int/float/bool/str` 的完整词匹配；不一致形态（call 参数）统一。守卫：五个赋值形态 + 三元/切片/字典键负向矩阵。

## 修复记录（2026-12-02）

1. **词边界 + 类型限定**（`literal.cc` StartsWithLiteralType）：胶水后缀只匹配完整词（匹配名后的字符必须非标识符字符），且限定 int/float/bool/str 四个可编译的标量转换；list/set/dict/tensor/void/bytes/fstr 不再匹配——落到 plain number + 注解解析，报 positioned 错误（`5:list` → "type mismatch for variable 'x'"，替代坏常量远处 TypeError）。
2. **glue str 词法越界**（`lexer.cc` TokenInLine）：glue str 令牌此前被当带引号字符串再吞 2 列引号，越过行尾读 `\0`（"unrecognized character '\x00'"，旧码即有）——用 `gluedTypeSuffix` 标志跳过引号列调整与 Unescape。
3. **call 参数统一**（`token.h` + `parser.cc` RejectCallArgAnnotation）：Token 加 `gluedTypeSuffix` 标志；`f(5:int)` 与 `f(5 : int)` 同样拒绝（"type annotation in call arguments is not supported"）。

守卫：`tests/lexer/test_numeric_suffix_glue.al`（四赋值形态语义锁定 + dict/slice/ternary 负向矩阵 + 容器嵌套）、`tests/lexer/test_numeric_suffix_glue_unknown_type.al(+.expected)`（未知名 positioned 错）、`tests/lexer/test_numeric_suffix_container_reject.al(+.expected)`、`tests/parser/test_call_arg_glued_suffix.al(+.expected)`。A/B：旧码 `{1:intValue,...}` 重词法为块（"invalid code block"）。焦点回归 lexer/parser/basic/control_flow/operators/functions/class/type_annot/error 全绿。
