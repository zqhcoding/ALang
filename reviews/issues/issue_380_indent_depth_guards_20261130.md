# Issue #380: [lexer/parser·中] 缩进一行只弹一档（语句挂错块）；dedent 不匹配静默接受；elif 链与嵌套 f-string 无深度守卫

- **分类**: 词法/解析（结构边界与递归深度）
- **风险**: 中（`:` 缩进块下语句静默挂进错误块；深链输入栈溢出崩溃）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P1 批次）

## 现象

1. 缩进闭合一行只弹一档且不重查当前行：`if a:` / `if b:` 双层块闭合时 `y = 2` 被词法进 if a 块、`z = 3` 才闭合外层——语句静默挂错块（Python 会 IndentationError）；dedent 到不匹配档位也静默接受。
2. `else if`/`elif` 链递归 ParseIf 无 DepthGuard（DepthGuard 只在 ParseStmts/ParseExpr/ParseUnary/ParseTypeExpr）：约 3 万个链式 elif 单行溢出原生栈。
3. 嵌套 f-string 每层完整 Lexer + ExpandFString 帧链，无上限：深层嵌套栈溢出。

## 修复方向

缩进闭合后重跑当前行的缩进处理直至与目标档位一致（不匹配即诊断）；ParseIf 入栈 DepthGuard；f-string 嵌套深度上限（复用 AL_PARSE_DEPTH）。守卫：三层块 + 语句归属断言、dedent 错档诊断、深 elif/深 f-string 上限诊断。
