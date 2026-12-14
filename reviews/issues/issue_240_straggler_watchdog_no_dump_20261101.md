#240 — [vm/看护/中] straggler-watchdog 守护不再触发 dump：子进程 CHILD-DONE，watchdog 未升级（诊断功能失效）

- **分类**: 运行时（GC safepoint barrier straggler（掉队者）× watchdog 升级判定），失效的是诊断功能，不是用户代码正确性
- **风险**: 中。依赖 watchdog 取 dump 的排障路径，在静机或子进程 churn（频繁创建销毁）场景拿不到 dump。#198 的三守卫本身全绿，失效范围是「该 abort 的场景不 abort」
- **日期**: 2026-11-01
- **状态**: resolved（2026-11-11 审计方复核通过）。开发方 2026-11-08 静机复验证据：守卫 3/3 PASS，子进程独立复跑 rc=134，dump "GC safepoint barrier straggler: quorum 3/4" 随进程写出，诊断契约恢复。经审计方独立复验确认：2026-11-11 HEAD `29e9586e` 守卫 3/3 PASS，重复 2 轮会话均如此。11-01 观察到的现象被 11-01..11-08 之间的批次消除（嫌疑方向：#214 per-executor 抢占通道、watchdog 升级判定批次）。登记时未写出文件，本单由 2026-11-07 审计方审计补建

## 观测行为（实测）

- 守卫 `tests/coroutine/test_co_safepoint_straggler_watchdog.al` 的子进程在静机
  单跑时正常完成（CHILD-DONE），watchdog 未升级 abort，dump 没有写出；
  会话起点基线（`0fc01199`）同样复现，这不是当日批次的回归。
- 嫌疑方向：子进程 churn 下的 barrier 请求/到达路径使主线程不再驻留 barrier wait，
  或预占轮次被反复重置。
- 关联：#198（quorum 卡死与 dump 理由精确化的主缺陷，已 resolved）。
  本单是它在 dump 触发判定上遗留的诊断缺口。

## 复现

```
静机单跑：output/bin/al tests/coroutine/test_co_safepoint_straggler_watchdog.al
# 期望（诊断契约）：构造的 straggler 形态应触发 watchdog 升级并落地 dump
# 实测（静机）：子进程 CHILD-DONE，无 dump；负载机上守卫按设计 PASS
```

## 处置方向

核对 watchdog 升级判定对「barrier 已到齐但主线程未驻留 wait」形态的覆盖；
如属静机时序差异（子进程提前完成），按诊断契约补一个「预占轮次重置」计数，
供排查时作为证据。
