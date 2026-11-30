# Issue #377: [parser·致命] `a : <非类型>` 解引用空 typeName 崩溃

- **分类**: 解析器（崩溃）
- **风险**: 致命（`a : 5` 单行即段错误，无任何诊断）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P1 批次）

## 现象

`ParseTypeDecl` 中 `ParseTypeExpr` 失败返回 nullptr 时仅 `ReportError`（非致命），后续路径既不在 `=`/`,` 处 bail 也不终止，直接 `MakeTypeDeclStmt(name, nullptr)`；`stmt.h` 构造解引用 `typeName->lineEnd` → SIGSEGV。输入形态：`a : 5`、`a : "str"`、`a : }`。

## 影响

用户打错一个字符即崩溃且无 caret 提示。

## 修复方向

typeName 为 null 时 fatal（对齐其它块解析的 FatalError 策略）；顺带补"无诊断计数门"检查（同票 #379 第 3 项根因）。守卫：三个形态负向，断言编译期报错且退出码非零、无崩溃。
