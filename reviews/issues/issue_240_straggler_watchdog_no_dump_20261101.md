#240 — [vm/看护/中] straggler-watchdog 守护不再触发 dump：子进程 CHILD-DONE，watchdog 未升级（诊断面失效）

- **分类**: 运行时（GC safepoint barrier straggler × watchdog 升级判定）——诊断面失效（非用户代码正确性）
- **风险**: 中：依赖 watchdog 转取证的排障路径在静机/子进程 churn 场景拿不到 dump；#198 的三守卫本身全绿，失效面是「该 abort 的场景不 abort」
- **日期**: 2026-11-01
- **状态**: **resolved（2026-11-11 蓝军复核通过）**——红方 2026-11-08 静机复验证据（守卫 3/3 PASS + 子进程独立复跑 rc=134 落地 "GC safepoint barrier straggler: quorum 3/4" dump，诊断契约恢复）经蓝军独立复验确认：2026-11-11 HEAD `29e9586e` 守卫 3/3 PASS ×2 会话，11-01 观察被 11-01..11-08 之间的批次消除（嫌疑面 #214 per-executor 抢占通道 / watchdog 升级判定批次）；立案时未落盘文件，2026-11-07 蓝军审计补建本单）

## 观测行为（实测）

- 守卫 `tests/coroutine/test_co_safepoint_straggler_watchdog.al` 的子进程在静机
  单跑时正常完成（CHILD-DONE），watchdog 未升级 abort，dump 不落地；
  会话起点基线（`0fc01199`）同样复现——非当日批次回归。
- 嫌疑面：子进程 churn 的 barrier 请求/到达路径使主线程不再驻留 barrier wait，
  或预占轮次被反复重置。
- 关联：#198（quorum 卡死与 dump 理由精确化的主缺陷，已 resolved——本单为其
  dump 触发判定的残余诊断缺口）。

## 复现

```
静机单跑：output/bin/al tests/coroutine/test_co_safepoint_straggler_watchdog.al
# 期望（诊断契约）：构造的 straggler 形态应触发 watchdog 升级并落地 dump
# 实测（静机）：子进程 CHILD-DONE，无 dump；负载机上守卫按设计 PASS
```

## 处置方向

核对 watchdog 升级判定对「barrier 已到齐但主线程未驻留 wait」形态的覆盖；
如属静机时序差异（子进程提前完成），按诊断契约补「预占轮次重置」取证计数。
