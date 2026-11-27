# tofix Issue #52: try 体内 break/continue 不再弹掉包裹 try 的 handler

- **开发方修复**：2026-09-14
- **对应 issue**：`issue_52_break_continue_disarms_try_20260913.md`（高，loop jump 与异常 handler 生命周期）
- **状态**：tofix（待审计方验收）

## 根因

CompileBreak/CompileContinue 按 Compiler 级全局 `tryDepth_` 发射 `Inst_TryExit`
（每层一条），该计数包含包裹循环的 try；而 VM 的 `InstTryExit` 无归属校验、
无条件 `pop_back()`。循环出口和循环头在词法上仍处于同一 try 体内。break/continue
提前弹掉 handler 后，同 try 区域内后续 `throw` 直接逃逸 catch。continue 在
"每轮重进"形态下偶然无害，但末轮 continue 与一切 break 都会留下没有
handler 的 try 尾部区域。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/compiler/compiler.cc` | CompileWhile/CompileFor/CompileForRangeSingle 三处循环入口记录 `pendingLoopEntryTryDepths_.emplace_back(tryDepth_)`（随 #51 引入的平行栈一并压弹）；CompileBreak/CompileContinue 只发射 `tryDepth_ - pendingLoopEntryTryDepths_.back()` 条 `Inst_TryExit`，即只弹循环体内部自开的 try |

行为变化：break/continue 跳转后，包裹循环的 try 的 handler 保持 armed；循环体内
自开的 try（每轮重进/末轮 break）仍被正确弹出，不泄漏。与 catch 体控制的既有
机制（CompileTry 的 liveOuterHandlers 记账）对齐。

## 验证记录（macOS arm64 / Apple M4，2026-09-14）

1. **守卫转正**：`tests/control_flow/test_break_in_try_body.al`（rc=0，catch 捕获
   boom）、`test_continue_in_try_last_iter.al`（rc=0，末轮 continue 后 throw 仍被捕获）。
2. **正交探针**（4 项全过）：① try 在循环体内 + break → 内层 handler 正确弹出、
   无泄漏；② 双层嵌套循环 × 双层 try + 内层 break → 外层 handler 不受影响；
   ③ 外层 try + 内层 try + while-break → 内外 throw 均按序捕获（hits=2）；
   ④ while 内 continue（非末轮）+ break 后 throw 仍被捕获。
3. **既有回归**：`tests/exception/test_catch_body_control_flow.al` rc=0（catch 体
   break/continue 机制不受影响）。全量回归见 `reviews/issues/summary.md` 阶段 5 节。

## 审计方验收记录（2026-09-15，rebase 后终态）

上游于 2026-09-15 独立合入同语义修复（`14c90117`：break/continue/return 走 try 退出
路径时运行 finally）。rebase 冲突解决后，本单的 tryDepth_ 差值实现被上游
`enclosingTries_`/`loopTryDepths_` 机制取代（该机制为本单语义的超集：循环内自开
try 逐层弹 handler + 内联 finally 体，包裹循环的 try 保持 armed；`#51` 的
code-object 归属校验叠加保留）。`pendingLoopEntryTryDepths_` 零残留，不存在冗余的重复实现。

复验（rebase 后重建）：两守卫 rc=0；正交探针 ①–④ 全过（内层 try break 无 stale
handler 泄漏——探针也覆盖了外层 try 抢先捕获陈旧 handler 的路径）；catch 体控制流回归
rc=0；`finally × break/continue` 顺序探针 rc=0（finally 在 continue/break 退出路径
按序运行、包裹 try 不被误弹）；ASan（macOS）0 报告。全量 838/838 + SPEC 357/357。
**resolved**。
