# Issue #51: 循环体内嵌套/匿名函数中的 break/continue 跨 code object 破坏外层指令流

- **日期**: 2026-09-13
- **状态**: resolved（2026-09-15 蓝军验收通过；见 `tofix_issue_51_resolved.md`）
- **严重度**: 高
- **类别**: 编译器正确性（loop patching × 嵌套函数）
- **发现途径**: 阶段 5 作用域/函数/控制流专项，实现审计假设 P0-1

## 现象

`break`/`continue` 出现在循环体内定义的**嵌套命名函数**或**匿名函数**中时，编译器不报错，
但生成的字节码在运行期必然崩溃——外层 code object 的任意指令 offset 被改写：

```
while (i < 3) { i += 1; function f() { break } }
# rc=1  IndexError: constant pool index 13 out of bounds (size=4)
#       报错位置为第 2 行第 5 列（首条语句），任何函数调用都未发生

for x : [1,2,3] { g = function() { break } }
# rc=1  IndexError: constant pool index 22 out of bounds (size=6)
```

两种形态均复现；错误在模块级执行第一条指令时即触发。

## 根因

- `lang/c/compiler/compiler.h:594-595`：`pendingBreakJumps_` / `pendingContinueJumps_`
  挂在 Compiler 对象上，`CompileFunction`（compiler.cc:1954-2228）进出新 code object 时
  **不保存/不复位**；
- `lang/c/compiler/compiler.cc:3783`（CompileBreak）/ `:3817`（CompileContinue）：
  jump 指令索引按 `CurrentCode()`（= 内层函数 code）记录，但压入的是外层循环的
  `pendingBreakJumps_.back()`；
- `lang/c/compiler/compiler.cc:3258-3262`（while）/ `:3613`（for）/ `:3739`（for-range）：
  循环结束时 `CurrentCode().insts[jumpIdx].offset = ...` 在**外层 code** 上按**内层 code
  的索引**改写——命中外层任意一条指令的 offset 字段；同时内层函数里的 `Inst_Jump`
  保持 placeholder offset = -1。
- 期望行为：编译期拒绝（复用既有的 `break statement not inside a loop` /
  `continue statement not inside a loop` 通道，compiler.cc:3778-3782 已存在）。

## SPEC 引用

- §5.3.1/§5.3.2（break/continue 属循环控制语句，作用于循环）；§6.5 嵌套函数（函数体
  是独立作用域）。SPEC 未定义「函数体内的 break」行为，但现状是**运行期崩溃 + 错位
  报错**而非可诊断的编译错误，违反错误处理基线（非法输入明确报错不崩溃）。

## 复现测试用例

- `tests/control_flow/test_break_in_nested_func.al` + `.expected`（命名嵌套函数形态，
  当前 FAIL：实际 IndexError ≠ 期望 `break outside loop` 编译期拒绝）
- `tests/control_flow/test_break_in_anon_func.al` + `.expected`（匿名函数形态，同上）

## 风险等级与危害

高。任何把 `break` 误写进循环内回调/闭包的代码都会触发**错位字节码破坏**：报错位置
与真实错误无关（指向首条语句）、错误类型（IndexError: constant pool）误导排障，且
崩溃点与缺陷点完全分离。守卫期望终态钉为编译期拒绝。

## 修复方案建议（蓝军仅建议，不合入）

1. 最小修复：`CompileBreak`/`CompileContinue` 增加「循环栈非空 **且**
   `innermostLoopCodeIndex == CurrentCodeIndex()`」校验，否则走既有
   `ReportError(... "break statement not inside a loop")`；
2. 或在 `CompileFunction` 保存/恢复两个 pending 栈（类似 `tryDepth_` 的
   `savedTryDepth` 模式，compiler.cc:2141），配合 patch 点校验 code 归属；
3. 守卫 `.expected` 已按方案 1 的期望终态落盘（`break outside loop` 需与实际采纳的
   消息对齐后同步，属 tofix 预授权范围）。
