# 185 — [vm/coroutine] 深等待链的嵌套泵触及栈守卫页（SIGBUS）；下游表现为 GC safepoint 始终无法到达的挂死

- **问题编号**: 185
- **问题分类**: VM 协程调度问题：嵌套泵没有深度计数，并与 GC safepoint 交互
- **风险等级**: 高。深等待链在默认并行调度和单 worker 下都会命中栈守卫页，静默 SIGBUS，没有任何诊断；下游宿主应用在无关负载下随机挂死
- **日期**: 2026-10-14
- **状态**: resolved。2026-11-07 蓝军验收通过：守卫测试 test_co_wait_chain_native_stack.al 在 coroutine 聚焦套件中 4 轮全绿；backtrace 展开器的修复形态已复核，无回归。


## 现象（实测证据）

1. `AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_wait_chain_native_stack.al`：
   SIGBUS（`[CRASH] why: SIGBUS`），回溯顶帧依次为
   `VM::SpawnCoroFromStack` ← `InstCo` ← `RunCoroSlice` ←
   `RunCoroUntilDone` ← `HandleCoroMethod` ← `InstCallMethodImm` ← `RunCoroSlice`。
   嵌套泵（等待方在自己的 native 栈内递归驱动被等待的协程）逐级递归，
   每级消耗数个大帧，与该测试头注释描述的形态一致：
   chain depth ~91 触到守卫页，主线程栈 8MB。
   崩溃摘要为 `slab bucket freelistHead=0x0 (unlocked)` 和
   `vm frame: (none - thread has not run a coroutine slice)`：崩溃线程尚未跑过
   协程切片，栈已在 SpawnCoroFromStack 内耗尽。
2. 下游宿主（ATUI `tests/ut/ut_event.al`，默认调度，无 stress 环境）：进程挂死，
   stderr 反复输出 `sysmon: GC safepoint unreached for 1017 ms -> preempt broadcast`。
   该现象与条件无关地复现；两侧仓库均处于干净基线时依旧复现。
3. 主轮与 `AL_CO_MAXPROCS=1` 轮下守护用例通过（深度阈值不同），仅 stress 轮放大后命中。

## 根因方向

`RunCoroUntilDone` 的 assist 分支与 `HandleCoroMethod` 的嵌套泵都没有 native
栈深度计数。等待链每级消耗数个大 native 帧，深链直接触及守卫页。现有的
parked-chain pin 守卫（报 "wait chain too deep"）只统计 park；本地切片泵不会
park、也不积累 pin，因此该守卫永不触发。修复方向：为嵌套泵建立每协程和
每 native 线程的深度计数，超过限制时抛出可捕获的递归/资源错误（与守护用例
固定的契约一致）；或者把泵改为显式链式驱动，不再消耗 native 栈。

下游 safepoint 挂死与之同族：深泵阻塞了 GC safepoint 的到达，sysmon 只能反复
preempt broadcast。深度计数方案实现完成后，需要复测确认两者是否同根。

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

---

## 附：wait-drive 深度上限对 ASan 构建的自适应（同日同号并入，原独立文档已并入本单）

## Category
VM / coroutine scheduler / diagnostic-build robustness

## Risk
Medium. Only the ASan build is affected (release/debug keep the calibrated cap), but the failure
mode is severe: a silent guard-page SIGBUS with truncated crash forensics, which is exactly the
shape the wait-chain test was written to forbid.

## Date
2026-10-14

## Status
FIXED (same day). `kDefaultMaxWaitDriveDepth` now adapts to the build type: 24 under ASan, 64
otherwise.

## Observed behavior (measured)
`AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_wait_chain_native_stack.al` on the ASan
build died with SIGBUS in 4/4 runs. It also reproduced 1/1 on the clean pre-refactor tree, so it is
unrelated to the memdbg decoupling:

- `[CRASH] why: SIGBUS`, fault addr `0x16d28bff8` / `0x16b5e7ff8` / `0x16f55fff8` / `0x16f4ebff8`.
  In every case the address is exactly 8 bytes below a page boundary, which is the stack guard page;
  fault pc inside `VM::SpawnCoroFromStack` (+1092), reached through `InstCoEl` while ~64 nested
  `HandleCoroMethod -> RunCoroUntilDone -> RunCoroSlice` pump levels were pinned (the 64-frame
  abort backtrace is truncated mid recursion).
- Main + single-worker rounds of the same suite passed; only the stress round (micro-slices force
  real nested pumps instead of inline slice completion) hit the overflow.

## Impact
Under ASan, a deep `co X(); X.wait()` chain dies on the guard page at nesting depth ~64 instead of
raising the catchable "coroutine wait chain too deep" RuntimeError the guard exists to provide. The
suite stress round failed on `test_co_wait_chain_native_stack.al`, and rounds were inconsistent:
fail in stress, pass in main/single-worker.

## Root-cause direction
`kDefaultMaxWaitDriveDepth = 64` was calibrated against non-ASan frames (~90 KB/level, 8 MB main
stack, ~2.5 MB headroom). ASan inflates the pump frames (per-local redzones, fake-stack frames) well
past that calibration, so the 64th level itself overruns the stack before the entry check can throw.
Stress scheduling is the only mode that prevents inline slice completion, which is why only that
round nests deeply enough to expose it.

## Fix
The default cap in `lang/c/vm/vm.h` now adapts to the build type (`LANG_ASAN_ACTIVE -> 24`, else
64). An explicit `AL_CO_WAIT_CHAIN_DEPTH` still overrides it. Verified: 5/5 stress runs PASS on the
ASan build, and the focused `gc,coroutine` suite (3 rounds incl. stress) is fully green.

## Reproduction
```
PYTHON_BIN=/opt/homebrew/bin/python3 bash build.sh -A -i
AL_CO_SCHED_STRESS=on timeout 60 output/bin/al tests/coroutine/test_co_wait_chain_native_stack.al
```
Pre-fix this exits 139 (SIGBUS) deterministically; post-fix it prints PASS.
