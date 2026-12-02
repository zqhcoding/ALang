# Issue #379: [parser·高] 解析静默接受家族（空模块/残缺 try 丢弃/非致命诊断后继续/多行字符串续行引号盲扫/f-string 引号花括号错切/空插值）

- **分类**: 解析器/词法（静默误收）
- **风险**: 高（语法错误被静默吞掉、编出与源码不符的程序且 exit 0）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-02，提交 `761ab32d`）

## 家族清单

1. 下标未闭合在 EOF（`arr[1`、`arr[`）：ParseSubscript 返回 nullptr 后 ParseStmts 以"部分进展"结束 → **空模块 exit 0**（对照：未闭合调用的孪生形态是致命，且有守卫钉住）。
2. 残缺 try（`try x`、`catch e` 无体）：ParseTry 内 LOG_E + return nullptr，try/catch 整条被丢弃，剩余行当普通语句解析，无诊断。
3. `obj.5`/`obj.class`：ReportError 后继续编译运行 exit 0（无诊断计数门）。
4. 多行字符串续行用 `strchr(line, quote)` 找闭引号：续行中的 `\"` 被当终止符（首行是转义感知的），后续文本变代码 token。
5. f-string 插值切分：匹配 `}` 时只数花括号不看引号（`{"a}b"}` 在字符串内 `}` 处截断）；重词法前剥 `\"` 的反斜杠（`m["a\"b"]` 变 `m["a"b"]`）；与 MatchFString 自身的引号感知不一致。
6. 空插值 `{}` 展开为零 token（`%"a{}b"` → "ab"、`println(%"{}")` 变零参调用）。

## 修复方向

每项改为 fatal 诊断（或按 SPEC 行为修正切分/转义逻辑）；加"存在诊断则退出码非零"的门。守卫：六形态负向矩阵（现 tests/parser 对未闭合调用有钉、对其余无）。

## 修复记录（2026-12-02）

1. **下标未闭合（项 1）**：ParseSubscript 全部已提交头（`[` 已吃）的 null-return 改 RejectUnterminatedSubscript / `expected expression after '['` FatalError（对齐未闭合调用的孪生形态）。`arr[1` → "unterminated subscript or slice, expected ']'"。
2. **残缺 try/catch（项 2）**：ParseTry 六处 LOG_E+return nullptr 全改 FatalError（try 头已提交无其它语句形态）：expected '{' after try / '}' after try body / variable name or '{' after catch / type name after ':' / '{' after catch (variable) / '}' after catch body。
3. **obj.5 / obj.class（项 3）**：实测 ReportError 打印三遍、部分属性链照常编译并运行（运行期 NameError）且**带错误诊断的模块照常写入 .alc 缓存**（后续模式轮加载坏缓存——runner 模式 2 曾因此得到 NameError 行为）。ParseAttribute 缺标识符改 FatalError：单条 positioned 诊断、exit 1、不写缓存。
4. **多行字符串续行（项 4）**：GetLiteral 续行闭引号扫描由盲 strchr 改转义感知（`\"`/`\'` 为内容、行尾反斜杠为内容）；首行扫描本就转义感知，现一致。
5. **f-string 插值切分（项 5）**：ExpandFString 配对 `}` 扫描引号感知（串内 `}` 不闭合、`\<quote>` 对为字面引号字符不切换状态）；提取表达式先按原文重词法（`m["a\"b"]` 转义保留），失败再回退作者转义风格（`{classify(\"error\")}` 剥 `\"`，探针尝试经 DiagnosticSink 静音，不污染 CLI 输出）。
6. **空插值（项 6）**：`{}` / 空白插值 fatal（"empty '{}' interpolation in f-string"）。

守卫：`tests/parser/test_subscript_unterminated_{eof,empty}.al(+.expected)`、`test_try_missing_body.al`、`test_catch_missing_body.al`、`test_attr_non_identifier_{num,keyword}.al`（obj.5 原磁盘文件为未跟踪实验残留，本次以新契约提交）、`tests/lexer/test_fstring_empty_interp.al(+.expected)`、`tests/lexer/test_multiline_string_fstring_scanning.al`（正向：续行转义引号 + 插值内引号键两种风格）；`tests/string/test_fstring_complex.al` 的 TestEmptyInterpolation 段钉住旧缺陷行为（`%"a{}b"`=="ab"），按票裁决移除并由专用守卫覆盖。焦点回归 lexer/parser/error/basic/string 全绿。
