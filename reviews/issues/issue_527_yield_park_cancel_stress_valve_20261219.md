# Issue #527: [coroutine·中高] plain stress 调度下 yield 停泊协程的取消被冻结阀扣满 2 秒并以未捕获故障浮出

- 类别：协程调度
- 风险：中高（SPEC 承诺取消 ≤1 slice；实际 2.0s 且 CancelledError 以 unhandled fault 形态逃出 body 的 catch）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-20 开发方修复完成，待审计方验收；修复记录见 reviews/issues/tofix_issue_527.md）

## 现象（实测，macOS arm64 release，`AL_CO_SCHED_STRESS=on`（无 AL_CO_MN=2），仓库守卫 6 跑 3 失败）

`tests/coroutine/test_co_generator_reentry_cancel.al` 第 3 段在 plain stress 环境下失败：

```
line 62: CancelledError: unhandled exception in coroutine: coroutine cancelled
line 86: AssertionError: cancel lands inside the body within the budget, took: 2.004593291087076
```

失败率约 50%（我方复跑 6 次中 3 次）。MN=2 环境（套件 stress 轮的固定形态）下 4/4 通过——套件 stress 轮恰好绕开该缺陷面。default 模式延迟 20-30ms 正常。失败形态双重：注入被 `kYieldParkFreezeMs=2000` 阀扣住；CancelledError 以 `[AL2001]` 未捕获协程故障浮出，body 内 `catch e : CancelledError` 未接住。

## 复现测试用例

`tests/coroutine/test_co_cancel_yield_park_stress.al`（守卫已写入仓库；运行方式 `AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_cancel_yield_park_stress.al`；缺陷概率约 50%，套件各轮不在该环境下运行故套件内绿）。

## SPEC 引用

§13.3/§24.3.1（取消投递 ≤1 slice；CancelledError 必须可被 body 捕获）。

## 源码证据

`lang/c/vm/core/coro/generator.cc`/`drive.cc` 的 yield 停泊档取消注入路径与 2s 冻结阀的交互；#109（yield 停泊与抢占停泊轮转资格分离）的轮转资格在该调度形态下未覆盖 yield-park。

## 影响

以 stress 方式验证取消语义的下游会在约一半的运行中看到 2s 延迟 + 未捕获异常；守卫 `test_co_generator_reentry_cancel` 在该环境不可靠。

## 修复方向

取消注入绕过 yield-park 冻结阀（阀只该约束轮转抢占，不该约束显式 cancel）；CancelledError 投递走可捕获通道。修复后 plain stress 复跑 20 次零失败。
