# tofix_issue_527 — plain stress 下 yield 停泊协程取消被 2s 阀扣住且以未捕获故障浮出

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-20 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_527_yield_park_cancel_stress_valve_20261219.md`

## 取证结论（COROTRACE + 指令级探针）

守卫失败的注入点落在协程体的 `try` 区域之外。stress 调度把时间片缩到
`kCoroYieldInterval/8`，守卫目标 `while true { try { yield } catch ...; w[0] += 1 }`
在两个语句窗口交替停车：yield 处（停车时活跃 handler=1）与 try-exit 到下一轮
try-enter 之间的迭代间隙（handler=0，实测逐片交替）。取消落在后者时，恢复点
（pc 在迭代间隙）不在任何 `try` 内，注入的 `CancelledError` 无法被 body 的 catch
接住，实测 `dispatch-catch ... handlers=0` → unhandled 故障。延迟面上，取消注入
还要等 `cancelRequested` 提升条件把 yield 停泊协程送进派发（该提升已在位），剩余
2s 形态源自取消送达依赖下一次派发点，而停泊冻结把派发推迟到阀满（修复后取消立即
提升派发资格，延迟回到时间片量级）。

## 修复（`lang/c/vm/core/coro/`、`vm.h`、`coro_types.h`）

1. **取消点投递**（`spawn.cc` `Inst_Yield`）：裸 `yield` 执行时若 `cancelRequested`
   置位，就地以 `TrThrow(CancelledError)` 投递——yield 是协程体的取消点，投递落在
   当时活跃的 `try` 内，body 的 catch 必然可见。
2. **越区注入推迟**（`slice.cc`）：恢复片首指令的注入前先看停车时的活跃 handler
   （`hf->exceptionHandlers` 恢复后是否为空）——停车在任何 `try` 内（handler 非空）
   保持原契约就地注入（可捕获，且不再让出的协程仍按 ≤1 片契约感知取消）；停车在
   所有 `try` 之外则推迟一片，交给下一次 `yield` 投递；推迟片内未让出，下一片按原
   契约首指令注入。两种形态投递均 ≤2 个派发点。
3. **停车唤醒标记**（`park.cc` `CoroForceWake` + `coro_types.h`
   `cancelWakePending`）：取消打断原语停车（channel/wg/stdin/IO/mutex/native）
   时置位——被打断的停车无"取消后继续"语义，恢复片必须就地注入（不走推迟）；
   标记在 WAITING→READY 发布前置位，派发方可见即消费。
4. **停车摘除统一**（`slice.cc` `CancelDetachParkedState`，vm.h 声明）：原注入路径
   的九项停车摘除（channel/wait-select/wg/waitAny/native-park/mutex/stdin/stdout/
   result-wait）收拢为一个 helper，首指令注入与 yield 点投递共用。

## 守卫

- `tests/coroutine/test_co_cancel_yield_park_stress.al`（审计方守卫，未改动）：
  `AL_CO_SCHED_STRESS=on` 直跑 20/20 通过（验收口径：20 次零失败）。
- `tests/coroutine/test_co_generator_reentry_cancel.al`（审计方守卫，未改动）：
  stress 环境 5/5 通过。
- 回归面：`test_co_cancel_contract.al`（取消注入契约钉，单 worker 轮）恢复通过；
  `test_co_wg_wait_timeout.al`、`test_co_stdin_cancel_parked.al`、
  `test_co_cancel_parked_io.al`、`test_co_cancel_send_window_race.al`（取消×停车族）
  全部通过；coroutine 聚焦套件六轮除既有独立红守卫（#525 确定性争议单的
  `test_co_channel_orphan_plain_recv_cancel.al`）外零失败。

## 规范

`SPEC_zh.md` 与 `SPEC_en.md` §14.2.3 补段：取消落在任何 `try` 区域之外时推迟到
下一次裸 `yield`（取消点）投递，不超过两个派发点。

## 验证记录（macOS arm64，release 构建，2026-12-20）

- 修复前：守卫 4 跑 3 失败（与单内 ~50% 一致），失败形态 `handlers=0` unhandled
  fault + 2.0s 延迟断言。
- 修复后：yield-park stress 守卫 20/20；reentry 取消守卫 stress 5/5；取消×停车族
  守卫全绿；coroutine/functions/control_flow/exception/socket/eventloop/jit/gc
  八类聚焦六轮除既有红守卫（#525 争议、#529、#519 守卫常量争议）外零失败。

## 待审计方

- 两台远端主机的 coroutine 类目复跑（含 stress 与 MN=2 轮）在修复批次 bundle 验证轮执行。

## 审计方验收记录（2026-12-30）

守卫 `tests/coroutine/test_co_cancel_yield_park_stress.al`、`tests/coroutine/test_co_generator_reentry_cancel.al`在四种调度模式下通过。
