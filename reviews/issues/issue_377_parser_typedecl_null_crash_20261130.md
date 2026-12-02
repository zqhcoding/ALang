# Issue #377: [parser·致命] `a : <非类型>` 解引用空 typeName 崩溃

- **分类**: 解析器（崩溃）
- **风险**: 致命（`a : 5` 单行即段错误，无任何诊断）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-02，提交 `fbd5e90c`）

## 现象

`ParseTypeDecl` 中 `ParseTypeExpr` 失败返回 nullptr 时仅 `ReportError`（非致命），后续路径既不在 `=`/`,` 处 bail 也不终止，直接 `MakeTypeDeclStmt(name, nullptr)`；`stmt.h` 构造解引用 `typeName->lineEnd` → SIGSEGV。输入形态：`a : 5`、`a : "str"`、`a : }`。

## 影响

用户打错一个字符即崩溃且无 caret 提示。

## 修复方向

typeName 为 null 时 fatal（对齐其它块解析的 FatalError 策略）；顺带补"无诊断计数门"检查（同票 #379 第 3 项根因）。守卫：三个形态负向，断言编译期报错且退出码非零、无崩溃。

## 修复记录（2026-12-02）

探针确认三形态（`a : 5`、`a : "str"`、`a : }`）全 SIGSEGV（fault addr 0x2c，即 `typeName->lineEnd` 偏移）。修复：`parser.cc` ParseTypeDecl 中 `typeName == nullptr` 分支由 ReportError（warning，非致命）改为 FatalError——头（name + `:`）已提交无法回溯为其它语句形态，对齐其它已提交块头的 FatalError 策略；诊断文案去掉 "warning: " 前缀，位置 caret 指向非法 token。

守卫三件：`tests/parser/test_typedecl_non_type_{int,str,brace}.al(+.expected)`——断言编译期 positioned 报错、exit 1、无崩溃。焦点回归 parser/lexer/error 全绿。
