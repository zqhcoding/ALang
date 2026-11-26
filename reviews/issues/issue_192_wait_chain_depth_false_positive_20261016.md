# 192 — [vm/coroutine] 单 worker 嵌套泵深度守卫误报：顺序 result 等待链在第 ~25 次即报 "wait chain too deep" 并使驱动泵卡死

## Category
协程运行时（nested-pump（嵌套驱动泵）的深度计数与 ASan 深度上限的交互）

## Risk
高 — 在 ASan 排查构建（`kDefaultMaxWaitDriveDepth=24`）下，任何顺序进行 25 次
`co X(); X.result` 型结果等待的程序都会命中守卫（可捕获异常），且后续 .result
观察会反复重投递同型错误。单 worker 轮套件有两项固定失败，并伴随 watchdog
楔死转储（卡死、持续无进展）。
release 构建（上限 64）同样会到达该限制，只是需要更长的等待链。

## Date
2026-10-16

## Status
resolved（2026-11-07 蓝军验收通过：test_co_mn_gc_result_waiters.al 与 test_co_wait_chain_native_stack.al 在单 worker 轮全部通过，coroutine 聚焦 4 轮没有跨轮不一致）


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

- `test_co_mn_gc_result_waiters.al`（30 轮 spawn + fire-and-forget（发射后不管）观察者 + 1 次
  最终 `fo.result`）：`Observe` 的 `t.result` 只有 1 层真实嵌套，却报深度 ≥24。
  深度计数与真实递归不符，疑似计数跨 wait 泄漏，或重投递路径缺少豁免。
- `test_co_wait_chain_native_stack.al:31`（`s.wait(5000)`）同轮出现同型失败。
- 两个测试在套件的单 worker 轮固定失败，main 轮和 stress（加压循环）轮通过，触发跨轮不一致告警。
- 伴随 watchdog 转储（30s 无进展 quiescent abort，main RUNNING、16 worker 空转、
  仅 1 个 timer 在架）：深度异常被丢弃后，驱动泵楔死无法推进。

## Root-cause direction

`lang/c/vm/core/coro/drive.cc` 中 WaitDone 的深度计数是 RAII 平衡的
（`++nestedDriveDepth_` 加 `DriveDepthGuard` 析构时的 `--`），静态读代码未发现泄漏点。需要排查：
1. 深度计数是否被某条不经过 WaitDone 的重入泵累加（assist/drive 的其它入口）；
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

判定标准：两个测试在单 worker 轮全部通过，且包含本守卫的全量三轮没有跨轮不一致。
