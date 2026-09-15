# Issue #33: SPEC §4.8.2/§16.7 输入运算符主示例语法 `name = >:input` 不可用

- **分类**：SPEC 一致性（I/O 运算符）
- **风险等级**：高（特性的首要示例语法实际不工作，赋值目标被静默丢弃）
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项闭环；实现修复或 SPEC 刷新已落地，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §BC1

## 现象

SPEC §4.8.2（1003–1022 行区段 @78cdcb41）以 `name = >:input` / `age = >:input` 作为主要读取语法；§16.7 示例同为 `x = >:input`；概述（24 行）`>:input 输入`。

实现中 `>:` 的读取目标是其**后**的名字：`lang/c/compiler/compiler.cc:4342`（`CompileStdCin`）把 `>:` 后的 `ExprType_Name` 编译为该变量的类型化读取语句。`name = >:input` 的实际行为：

- `name =` 被静默丢弃（`ParseAssign` 在 RHS 解析失败时不回退已消费 token），bytecode 仅剩 `StdCin input`；
- `name` 未被赋值，后续使用报 `NameError: not defined symbol: 'name'`；
- 若后续不再使用 `name`，则**全程静默**（exit 0），输入值去向不明。

实际可用形式是先声明后读取：`x : int` + `>: x`（`tests/io/test_stdin.al` 中所有 `name = >:input` 形态示例均被注释，旁证）。

另：SPEC 1001 行"`input()` 作用等同于 `>:input`"不准确——`input()` 表达式自动推断类型、EOF 返 void、非法数字降级 str（`lang/c/vm/vm.cc:8529`）；`>: x` 类型化读取、EOF 抛 `EOFError`、非法数字抛 `ValueError`。两者差异 SPEC 未区分。

## 复现

```bash
echo 42 | ./output/bin/al -c 'name = >:input
<: name'    # NameError: not defined symbol: 'name'（name 未被赋值）
printf 'x : int\n>: x\n<: x\n' > /tmp/in.al && echo 42 | ./output/bin/al /tmp/in.al   # 42（正确形态）
```

## 修复方案建议（供开发者合入）

1. §4.8.2/§16.7/概述改为文档化 `>: x`（配合 `x : 类型` 声明）语句形式，删除/降级 `name = >:input` 示例。
2. 注明 `input()` 与 `>: x` 的差异：EOF（void vs EOFError）与解析失败（降级 str vs ValueError）。
3. 可选实现侧增强：对 `name = >:input` 形态给出指引性编译错误（当前静默丢弃赋值目标）。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；协程语境下的输入语义矛盾归 #47
