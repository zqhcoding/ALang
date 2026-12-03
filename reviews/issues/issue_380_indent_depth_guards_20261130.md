# Issue #380: [lexer/parser·中] 缩进一行只弹一档（语句挂错块）；dedent 不匹配静默接受；elif 链与嵌套 f-string 无深度守卫

- **分类**: 词法/解析（结构边界与递归深度）
- **风险**: 中（`:` 缩进块下语句静默挂进错误块；深链输入栈溢出崩溃）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-02，提交 `546427c7`）

## 现象

1. 缩进闭合一行只弹一档且不重查当前行：`if a:` / `if b:` 双层块闭合时 `y = 2` 被词法进 if a 块、`z = 3` 才闭合外层——语句静默挂错块（Python 会 IndentationError）；dedent 到不匹配档位也静默接受。
2. `else if`/`elif` 链递归 ParseIf 无 DepthGuard（DepthGuard 只在 ParseStmts/ParseExpr/ParseUnary/ParseTypeExpr）：约 3 万个链式 elif 单行溢出原生栈。
3. 嵌套 f-string 每层完整 Lexer + ExpandFString 帧链，无上限：深层嵌套栈溢出。

## 修复方向

缩进闭合后重跑当前行的缩进处理直至与目标档位一致（不匹配即诊断）；ParseIf 入栈 DepthGuard；f-string 嵌套深度上限（复用 AL_PARSE_DEPTH）。守卫：三层块 + 语句归属断言、dedent 错档诊断、深 elif/深 f-string 上限诊断。

## 修复记录（2026-12-02）

1. **缩进闭合（项 1）**：HandleNewLineIndent 的 dedent 分支弹出**所有**宽于当前行的档位（首个 phony `}` 当轮发射，其余经 `pendingIndentCloses_` 在 NextToken 顶部逐个排放）；column_==0 与 EOF 路径同改（每档一个 phony，替代 clear+1）。弹出后栈顶宽度不等于当前行宽度 → "unindent does not match any outer indentation level" fatal；比当前块更深且前一 token 非块头 → "unexpected indentation (no block opener at this depth)" fatal。判别形态：三级块一行跨两级 dedent（`m2 = 22` 落 outer）——A/B 旧码 NameError（m2 挂进 inner）、新码 22。
2. **elif 链（项 2）**：ParseIf 顶部加 stmtDepth_ DepthGuard（链直接递归 ParseIf，中间无 ParseStmts 帧）。3 万链 SIGSEGV → "nesting too deep (limit 1000)"。
3. **f-string 嵌套（项 3）**：ExpandFString 入口 `thread_local` 计数 + 共享 `AL_PARSE_DEPTH` 限（默认 1000）→ "f-string interpolation nesting too deep"。附带修复：verbatim 探针改 raw-fstring 模式（探针不下沉展开递归）——此前探针/真实双路逐层分叉导致深链指数级重词法（1200 层 >60s 挂死），raw 探针后 0.05s 出诊断；真实词法仍展开嵌套 f-string（`%"v {str(%"{2}")}"` == "v 2" 保持）。

守卫：`tests/lexer/test_indent_block_levels.al`（跨两级 dedent 归属 + 单级归属）、`test_indent_mismatch_dedent.al(+.expected)`、`test_indent_deeper_no_opener.al(+.expected)`、`tests/parser/test_elif_chain_depth.al(+.env/.expected)`（AL_PARSE_DEPTH=50 + 120 链）、`tests/lexer/test_fstring_nesting_depth.al(+.env/.expected)`（80 层嵌套）。焦点回归 lexer/parser/error/basic/string/control_flow 全绿。
