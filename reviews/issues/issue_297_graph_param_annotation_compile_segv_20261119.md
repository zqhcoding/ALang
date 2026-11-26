# Issue #297 — [graph/编译器] 裸注解图参数编译 SIGSEGV（fault addr 0x0）

- **类目**：graph（编译器）/ 崩溃
- **风险**：高（默认构建即崩；`tests/graph` 为默认套件常驻类目，崩溃可稳定复现）
- **日期**：2026-11-19
- **状态**: resolved（同 session 完成修复与验收：`test_graph_params.al` 直接运行三轮全部
  通过；`--only graph,type_annot` 两个焦点类目也三轮全部通过）

## 现象（实测）

编译 `tests/graph/test_graph_params.al` 时 SIGSEGV。当日 crash 目录有三份同签名日志
（11:03 一份对应旧构建的 UUID，11:12 两份与当前使用的二进制 UUID 一致）。对故障点做了
二进制级现场排查：

- fault addr `0x0`；fault pc 落在 `Compiler::CompileGraph` 符号区间内（+0x910，
  符号区间 0x2438 字节，frame pc +0x658 与 fault pc 均在界内，排除符号错位）；
- 故障指令序列 `ldr x8,[x8,#0x10]; ldr w8,[x8]; cmp w8,#0xd` 与
  `argStmt->stmt.Assign.value->type == ExprType_Literal`（`value`@0x10、
  `ExprNode.type`@0、`Literal`=13）逐字段吻合；
- 调用链 `Compile → VisitList → Visit → CompileFunction(bl/blr 分发) → CompileGraph`，
  与该测试「graph 全部定义在函数体内」的形态一致。

## 复现命令

```bash
output/bin/al tests/graph/test_graph_params.al   # 修复前 SIGSEGV（崩溃点在第 4 个子测试 TestParamWithType）
```

触发形态：`graph annotated(x : tensor, y : tensor)`，即带裸注解的图参数。

## 影响

- `tests/graph/test_graph_params.al` 崩溃，`tests/graph` 类目不可用；
- 任意「函数体内定义带裸注解参数的图」的脚本编译即崩（无诊断输出）。

## 根因

参数注解特性使 parser 将裸注解参数（`name : type`）产出为
`Assign{value=nullptr, typeName=非空}`（parser.cc 裸注解分支）。`CompileFunction`
与类方法参数循环（stmt_class.cc）当时同步补了 `value == nullptr` 分支，但
`CompileGraph` 的参数循环漏补：它的带默认值分支仍直接解引用
`Assign.value->type`，于是解引用了空指针。

修复前的旧行为下（parser 直接丢弃注解）该测试可以通过，因此这是 11-18 参数注解
特性窗口引入的回归；测试文件自 11-06 起未改动。

## 修复

`CompileGraph` 参数循环补裸注解分支（记录 argName + 空默认 Constant +
`RecordParamAnnotation`），带默认值分支同步记录注解，形态与 `CompileFunction` /
类方法参数循环的三分支保持一致；其余无效形态维持 `RaiseFrontendFatal`
("invalid graph parameters.") 引导报错。

## 守卫

`tests/graph/test_graph_params.al`（既有用例即回归守卫面：`TestParamWithType` 覆盖
裸注解形态，`TestParamDefault` 覆盖带默认值 + 注解记录路径）。
