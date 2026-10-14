# 185 — [vm/coroutine] 深等待链嵌套泵击穿栈守卫页（SIGBUS）；下游表现为 GC safepoint 永不达的挂死

- **问题编号**: 185
- **问题分类**: VM 协程调度（嵌套 pump 无深度核算）× GC safepoint
- **风险等级**: 高（深等待链在默认并行与单 worker 下都会命中栈守卫页，静默 SIGBUS 无任何诊断；下游宿主应用在无关负载下随机挂死）
- **日期**: 2026-10-14
- **状态**: open（守护用例已在树上：`tests/coroutine/test_co_wait_chain_native_stack.al`，主轮/单 worker 轮通过、stress 轮仍按守卫页死亡）
- **发现路径**: 下游 ATUI 全量套件 UT-EVENT 挂死 + `AL_CO_SCHED_STRESS=on` 下守护用例直接 SIGBUS

## 现象（实测证据）

1. `AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_wait_chain_native_stack.al`：
   SIGBUS（`[CRASH] why: SIGBUS`），回溯顶帧
   `VM::SpawnCoroFromStack` ← `InstCo` ← `RunCoroSlice` ←
   `RunCoroUntilDone` ← `HandleCoroMethod` ← `InstCallMethodImm` ← `RunCoroSlice`
   ——嵌套泵逐级递归，每级数个大帧，与该测试头注释描述的形态一致
   （chain depth ~91 触守卫页，8MB 主线程栈）。
   崩溃摘要：`slab bucket freelistHead=0x0 (unlocked)`、
   `vm frame: (none - thread has not run a coroutine slice)`——崩溃线程尚未跑过
   协程切片，栈已在 SpawnCoroFromStack 内耗尽。
2. 下游宿主（ATUI `tests/ut/ut_event.al`，默认调度，无 stress 环境）：进程挂死，
   stderr 反复输出 `sysmon: GC safepoint unreached for 1017 ms -> preempt broadcast`。
   与条件无关地复现（两侧仓库均处于干净基线时依旧）。
3. 主轮与 `AL_CO_MAXPROCS=1` 轮下守护用例通过（深度阈值不同），仅 stress 轮放大后命中。

## 根因方向

`RunCoroUntilDone` 的 assist 分支与 `HandleCoroMethod` 的嵌套 pump 均无 native
栈深度核算：等待链每级消耗数个大 native 帧，深链直接击穿守卫页；现有的
parked-chain pin 守卫（"wait chain too deep"）只统计 park，本地切片 pump 不
park、不积累 pin，因而永不触发。修复方向：为嵌套泵建立每协程/native 线程的
深度计数，超限抛可捕获的递归/资源错误（与守护用例钉死的契约一致），
或者改泵为显式链式驱动（不消耗 native 栈）。

下游 safepoint 挂死与之同族（深泵阻塞 GC safepoint 到达，sysmon 只能反复
preempt broadcast），需在深度核算落地后复测确认是否同根。

## 复现命令

```bash
cd <alang-checkout>
AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_wait_chain_native_stack.al
# → SIGBUS（主轮/单 worker 轮通过）

# 下游挂死复现（宿主应用，二进制取自环境变量）：
cd <atui-checkout>
AL_BIN=<alang-checkout>/output/bin/al timeout 120 $AL_BIN tests/ut/ut_event.al
# → exit 124 挂死，stderr 反复 "GC safepoint unreached ... preempt broadcast"
```
