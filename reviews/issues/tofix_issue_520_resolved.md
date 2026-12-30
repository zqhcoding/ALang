# tofix_issue_520 — 跨协程全局重绑：park 恢复路径多消费一次旧值

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-19 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_520_jit_global_rebind_park_replay_20261219.md`

## 根因

发现单记录的 +7.0 差值来自「分支方向翻转出口回落循环头重放已提交窗口」，不是
park 恢复本身。`if i == 1500 { ... }` 编译为融合的局部-常量比较跳转；录制时条件
为假（沿跳转路径录制，then 体不在 trace 内）。运行到 i==1500 条件翻真时守卫触发，
该出口的恢复点被登记为循环头（startPc_），解释器从循环头重跑——上一条语句
`total = total + gVal` 已由编译执行提交，带着旧 gVal 再执行一次，恰好多 +7.0。

栈操作数形态的 `Inst_CompareJumpFalse` 在早前批次已把翻转出口修到 then 体入口
（fall-through），五个融合变体（局部-常量 int/float、局部-局部 int/float、
局部-常量字符串）仍回落循环头，是同一修复漏掉的兄弟分支。

关联面（同族回放源，随本单一并闭合）：回退调用帮助函数从不报告 park/异常三态
status（编译站点早已实现三分支，park stub 是死代码），且原生方法
（channel.send/recv、容器/coro/异常方法）不在扁平方法表里，回退一律 status=1
回落循环头——重放窗口的另一个来源。#519 已接通异常通道，本单接通 park 通道并把
非字节码方法委托给解释器自身派发。

## 修复

1. `trace_recorder.cc` 五个融合比较跳转的翻转出口改恢复到 fall-through
   （currentPc_，即 then 体入口），对齐栈操作数形态的既有契约：比较已消费自身
   操作数，fall-through 的字节码栈深等于循环头深度，且比较之前已提交的语句不再
   重跑。
2. `jit_runtime.cc` `JitCallMethodRuntime`：字节码方法路径在
   `CallFunctionAndReturn` 返回后检测 `coroYieldRequested_`，将被调方停车时把
   traced 帧的 pc 指到调用后 pc（新增 resumePc 实参，两个后端站点随 6 参签名
   同步），返回 `kJitParkStatus`——编译站点随即走 park stub，保留 trace、不改
   停车续延 pc；被调方完成后续延从调用后 pc 继续，窗口不重放。
3. 扁平方法表未命中的派发（原生模块方法、内建容器/coro/异常方法、动态属性）改
   委托解释器 `InstCallMethod`（新增 `VM::CallMethodFromJit` 公有入口）：操作数按
   解释器栈布局重压后派发，rendezvous send/recv 经解释器自身的停车契约
   （pc 回卷到调用处、操作数留在栈上），不再以 status=1 回落循环头重放。
   异常路径沿用 #519 的暂存重抛通道。

## 守卫

`tests/jit/test_jit_global_rebind_across_park.al`（审计方守卫，未改动）：解释器
与 JIT 同为 12755.5，守卫直跑 PASS。

## 验证记录（macOS arm64，release 构建，2026-12-19）

- 修复前：守卫程序 JIT 下 `total=12762.5`（恒差 +7.0 = 一次旧值累加重放）；
  --jit-dump 证实翻转出口（exitId=9）的恢复 pc=4（循环头）。
- 修复后：探针与守卫 JIT 下 `total=12755.5`，与解释器一致；`--jit-dump` 复核
  翻转出口恢复点落在 then 体入口。
- 聚焦回归：`bash tests/run.sh --only jit,coroutine,control_flow,functions`
  仅余四张与本修复无关的独立 RED 守卫（#526/#530/#525/#529 与 #519 守卫的
  常量错误），零意外失败。
- 平台维度：Linux gcc 与 Windows MSVC 的复跑在修复批次 bundle 验证轮执行
  （本票原形态为确定性错值，与平台代码生成无关）。

## 审计方验收记录（2026-12-30）

守卫 `tests/jit/test_jit_global_rebind_across_park.al` 在 JIT 开启与 `-j=disable` 两种模式下通过。
