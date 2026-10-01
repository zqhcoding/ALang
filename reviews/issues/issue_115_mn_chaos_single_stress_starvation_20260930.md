# Issue #115 — [协程/低·既有] 单 worker + stress 组合下 mn_chaos worker 组饥饿（churn 计数地板失守）

- **分类**: 协程运行时（单 worker 调度活性 / #105 同族组合面）
- **风险**: **低**（仅极端组合的活性问题：测试断言地板失守，无内存错误/无崩溃；默认门禁三轮不覆盖该组合）
- **日期**: 2026-09-30
- **状态**: open（**长期既有**，非近期批次引入——蓝军 2026-09-30 扩展矩阵发现后 A/B 定界）

## 现象

`AL_CO_MAXPROCS=1 AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_mn_chaos.al`
约 40% 概率 `FAIL: allocation churn did not run: {a: 15, b: 18~20, c: 40}`：

- 失败轮 worker 组总推进量恒定卡死在 {a≈15, b≈18-20, c=40}（跨四个构建**快照完全一致**，
  疑似全部 worker 在同型调度点集体滞留——候选：`fan.send` 会合阻塞 / sleep 停泊在放大
  单 worker 泵下的唤醒丢失）；
- 通过轮计数健康（53-56 / 90-97 / 620-640，地板 a+b>=6、c>=100）；
- c 地板 40/100 为唯一失守项（a+b=33 远超 6）。

## A/B 定界（均 AL_CO_MAXPROCS=1 AL_CO_SCHED_STRESS=on ×5）

| 构建 | 失败 |
|---|---|
| `804e19fb`（阶段 7.5 审计基线，2026-09-28） | 2/5 |
| `35aa2918^`（59e4a74a，#109 修复前） | 3/5 |
| `61e0880c`（#111 楔死修复前） | 4/5 |
| 当前（48228524..） | 4/5 |

各代失败率同量级 → 非任何修复批次引入，属单 worker+stress 组合的长期抖动面（阶段 7.5
审计 6 模式矩阵当期未命中）。与 #105（单 worker 路径 select 撕除/spawn 链缺口）同族，
建议随单 worker 专项一并处置。

## 复现

```bash
AL_CO_MAXPROCS=1 AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_mn_chaos.al
# ~40% rc=1（固定种子 20260922，失败由调度放大决定，非输入随机）
```

## 复现用例（已落盘）

- **驱动**：`tests/coroutine/scheduler_probes/probe_chaos_single_stress.al` —— 环境内钉
  `AL_CO_MAXPROCS=1 + AL_CO_SCHED_STRESS=on`，循环跑 mn_chaos 5 次并捕获卡死计数快照。
  2026-10-01 实测 4/5 复现（快照 {15,20,40} 与立案时一致）。单 worker 专项修复后须 0/5。
- **单发**：`AL_CO_MAXPROCS=1 AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_mn_chaos.al`
