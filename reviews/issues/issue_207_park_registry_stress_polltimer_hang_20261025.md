#207 — [scheduler/stress] test_co_park_registry_dedup stress 轮概率性 quiescent-pump 挂起（1/24）：select-park 轮询定时器疑似丢失重挂

- **类别**：M:N 调度器（stress × select-park × 定时器交付）
- **风险**：中（stress 轮 1/24 概率挂死 30s 后 watchdog abort；与 #200 修复的
  double-run 面不同——本形态为**挂起**而非 double-run，double-run FATAL 在
  24 轮中零复现，`7a38e9fa` 修复本体成立）
- **日期**：2026-10-25
- **状态**: resolved（2026-11-07 蓝军验收通过：守卫 test_co_safepoint_wait_point_survives.al（自适应 stress 轮）于 coroutine 聚焦 4 轮全绿；三面收口（UAP 修复/洪泛归并第五族/慢收集判基线）复核成立）


## 观测行为（实测，macOS arm64，HEAD 2bb77e7a 代码面）

`AL_CO_SCHED_STRESS=on AL_MARK_VERIFY=1 output/bin/al
tests/coroutine/test_co_park_registry_dedup.al` ×24：23 PASS，1 次 30s 无进展
→ watchdog abort（rc=134，dump 落盘后按取证纪律未入树，决定性要素如下）：

```
Reason: quiescent blocking pump: no coroutine progress for 30s and nothing armed on the event loop
Coroutines in readyQueue_: 1
  #1 (main) State: RUNNING retryPc: 0 Call stack: (empty)   ← 根壳形态（#200 单内已定性为合法）
  #2 Pinger  state=WAITING queued=1 parkedChan=1 retryPc=6
  #3 Spinner state=WAITING queued=1 parkedChan=1 retryPc=7
Watchers: 0
Timers: 2 firing: 0
```

矛盾点：dump 文案「nothing armed」与 `Timers: 2` 并存——两枚定时器在册但
`firing: 0`（到期触发扫描零命中）。Pinger/Spinner 停在 channel park 且其
select-park 轮询 timer（#184 定性的 5ms poll 节奏）不在 armed 集合——疑似
park 时的轮询定时器丢失重挂或 deadline 记账漂移，停车者永不再醒，阻塞泵
quiescent 判死。

## 与 #200 的关系

`7a38e9fa`（READY 化后移 + deferredWake）修复的 double-run 面 24 轮零复现；
本挂起为**另一面**（唤醒/定时器交付），不阻塞 #200 修复本体的验收，但
stress 轮稳定性缺口仍在。deferredWake flush 与定时器重挂的交互是首要
嫌疑面（红方下轮排查方向）。

## 复现

```bash
for i in $(seq 1 24); do
  AL_CO_SCHED_STRESS=on AL_MARK_VERIFY=1 timeout 120 \
    output/bin/al tests/coroutine/test_co_park_registry_dedup.al || echo "HIT $i"
done   # ~4% 概率 watchdog abort
```

## SPEC 引用

- §13.3（停车/唤醒）、§24.3.1/§24.4（watchdog quiescent 判据——本形态下
  watchdog 按设计工作，缺陷在停车者无法被唤醒）
