# tofix Issue #51: 循环内嵌套/匿名函数中的 break/continue 改为编译期拒绝

- **红方修复**：2026-09-14
- **对应 issue**：`issue_51_break_in_nested_func_corruption_20260913.md`（高，loop patching × 嵌套函数）
- **状态**：tofix（待蓝军验收）

## 根因

`pendingBreakJumps_`/`pendingContinueJumps_` 挂在 Compiler 对象上（compiler.h），而
`CompileFunction` 进出新 code object 时既不保存也不复位这两个栈。循环体内定义的
嵌套/匿名函数编译 `break` 时：jump 指令索引按内层 code 记录，却压入外层循环的
pending 栈；循环结束时 patch 在**外层 code** 上按**内层索引**改写任意指令的
offset 字段（内层 Jump 保持 placeholder -1），运行期第一条指令即触发
`IndexError: constant pool index N out of bounds`，报错位置与缺陷点完全分离。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/compiler/compiler.h` | 新增 `pendingLoopCodeIndices_`/`pendingLoopEntryTryDepths_` 两个平行栈（后者供 break/continue 的 try 归属判定使用），随循环进出压弹 |
| `lang/c/compiler/compiler.cc` | CompileWhile/CompileFor/CompileForRangeSingle 三处循环入口压入 `CurrentCodeIndex()`，出口弹出；CompileBreak/CompileContinue 在发射任何指令**之前**校验「循环栈非空 **且** `pendingLoopCodeIndices_.back() == CurrentCodeIndex()`」，不满足则走既有 `ReportError(... "break/continue statement not inside a loop")` 编译期拒绝通道 |
| `tests/control_flow/test_break_in_nested_func.expected`、`test_break_in_anon_func.expected` | 守卫消息按 issue 预授权与实际采纳消息对齐：`break outside loop` → `break statement not inside a loop`（既有通道措辞） |

行为变化：break/continue 出现在任何函数体内（命名嵌套/匿名，无论是否定义在循环内）
一律编译期拒绝——函数体是独立作用域（§6.5），break 从未合法越过 code object 边界。
循环体自身的 break/continue 不受影响。

## 验证记录（macOS arm64 / Apple M4，2026-09-14）

1. **守卫转正**：`test_break_in_nested_func.al` / `test_break_in_anon_func.al`
   → rc=1 + `break statement not inside a loop`（编译期、无 caret 错位、无 IndexError）。
2. **正交探针**：顶层裸 `break`/`continue` 仍走同一拒绝通道；循环体内 break（含
   try 包裹、闭包调用后 break）行为不变（`while` 内 `f = function(){ return i }` +
   `if (i==3) { break }` 探针 rc=0，计数正确）。
3. 全量回归见 `reviews/issues/summary.md` 阶段 5 节。

## 蓝军验收记录（2026-09-15，rebase 后终态）

验收基于重放后的合并实现（`git pull --rebase` 与上游 14c90117「try 退出路径运行
finally」同域冲突已解）：最终形态为**上游 finally 机制（`enclosingTries_`/
`loopTryDepths_`）+ 本单 code-object 归属校验（`pendingLoopCodeIndices_`）**，二者
职责正交——归属校验防跨 code 改写，loopTryDepths_ 管辖 handler 弹出范围；已被
取代的 `pendingLoopEntryTryDepths_` 全部移除（compiler.h/cc 零残留），三处循环入口
push/pop 对称无冗余。

复验（rebase 后重建）：两守卫 rc=1 + 新消息；顶层裸 break/continue、函数体内
break/continue（命名/匿名/双层嵌套/在环或不在环）6 探针全部编译期拒绝；循环体内
经闭包调用的 break 行为不变（rc=0 计数正确）；`finally × break/continue` 交互探针
rc=0；ASan（macOS）0 报告。全量 838/838 + SPEC 357/357。**resolved**。
