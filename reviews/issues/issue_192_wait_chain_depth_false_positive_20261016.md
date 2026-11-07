# 192 — [vm/coroutine] 单 worker 嵌套泵深度守卫误报：顺序 result 等待链在第 ~25 次即报 "wait chain too deep" 并楔死泵

## Category
协程运行时（nested-pump 深度核算 × ASan 深度上限）

## Risk
高 — ASan/取证构建（`kDefaultMaxWaitDriveDepth=24`）下，任何顺序进行 25 次
`co X(); X.result` 型结果等待的程序都会命中守卫（可捕获异常），且后续 .result
观察反复重投递同型错误；单 worker 轮套件两项固定红 + watchdog 楔死转储。
release 构建（上限 64）同样会到达，只是需要更长链。

## Date
2026-10-16

## Status
resolved（2026-11-07 蓝军验收通过：test_co_mn_gc_result_waiters.al 与 test_co_wait_chain_native_stack.al 于单 worker 轮转绿，coroutine 聚焦 4 轮零跨轮不一致）


## Observed behavior (measured)

ASan 构建、`AL_CO_MAXPROCS=1`（single-worker 轮）：

```
$ AL_CO_MAXPROCS=1 output/bin/al tests/coroutine/test_co_mn_gc_result_waiters.al
tests/coroutine/test_co_mn_gc_result_waiters.al:25:11: RuntimeError: unhandled exception in
coroutine: coroutine wait chain too deep (native stack budget 24 nested pumps;
tune AL_CO_WAIT_CHAIN_DEPTH)      <- 同型错误重复 7 次（观察重投递）
[SWEEPLIVE] ...
PASS test_co_mn_gc_result_waiters
tests/...:25:12: RuntimeError: coroutine wait chain too deep ...  <- 最终 liveness 对同样命中
rc=1
```

- `test_co_mn_gc_result_waiters.al`（30 轮 spawn+fire-and-forget 观察者 + 1 次
  最终 `fo.result`）：`Observe` 的 `t.result` 只有 1 层真实嵌套，却报深度 ≥24 ——
  深度计数与真实递归不符（计数疑似跨 wait 泄漏或重投递面缺豁免）。
- `test_co_wait_chain_native_stack.al:31`（`s.wait(5000)`）同轮同型失败。
- 双测在套件单 worker 轮固定失败（main 轮/stress 轮通过）→ 跨轮不一致告警。
- 伴随 watchdog 转储（30s 无进展 quiescent abort，main RUNNING、16 worker 空转、
  仅 1 个 timer 在架）：深度异常被吞后驱动泵楔死。

## Root-cause direction

`lang/c/vm/core/coro/drive.cc` WaitDone 的深度核算为 RAII 平衡
（`++nestedDriveDepth_` + `DriveDepthGuard` 析构 `--`），静态读无泄漏点；需要排查：
1. 深度计数是否被某条**不经过 WaitDone 的重入泵**累加（assist/drive 的其它入口）；
2. 观察重投递是否复用了初次抛出的异常对象（`setCoroFaultRedelivery` 家族），使
   首次误报被放大为每次观察必报；
3. 单 worker 汇合点（`RunCoroUntilDone` 的嵌套泵）在 30 组观察者排队下是否存在
   未递减路径。

## Reproduction

```
bash build.sh -A && bash build.sh -i          # ASan 构建（上限 24）
AL_CO_MAXPROCS=1 timeout 120 output/bin/al tests/coroutine/test_co_mn_gc_result_waiters.al
AL_CO_MAXPROCS=1 timeout 120 output/bin/al tests/coroutine/test_co_wait_chain_native_stack.al
# release 构建需更长顺序链（上限 64）复现同型
```

闭环判据：两测在单 worker 轮转绿、全量三轮含本守卫无跨轮不一致。
