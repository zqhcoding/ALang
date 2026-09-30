# Issue #108 — [协程/中] #96 残留：单 worker + stress 下 coro-obs 前置状态使 waitAll 双故障逃逸

- **分类**: 协程运行时（单 worker legacy 路径 × AL_CO_SCHED_STRESS 组合）
- **风险**: **中**（默认门禁三轮〔并行/单 worker/stress〕均不命中该组合；扩展矩阵发现）
- **日期**: 2026-09-29
- **状态**: resolved（2026-09-30 蓝军验收通过，见 `tofix_issue_108_resolved.md`；根因为故障分类标记的异常路径泄漏，
  macOS 平态与 Windows/单 worker+stress 组合同源）

## 现象（实测，macOS arm64 release @修复批次 HEAD）

| 模式 | `probe96_combo.al`（coro-obs 前置 → waitAll 双故障） |
|---|---|
| 默认并行 | 3/3 通过 |
| AL_CO_MAXPROCS=1 | 3/3 通过 |
| AL_CO_SCHED_STRESS=on | 3/3 通过 |
| **AL_CO_MAXPROCS=1 + AL_CO_SCHED_STRESS=on** | **0/3 致死**（故障以"无人观察"渲染后进程退出，观察者 try 无机会介入） |

红方修复批次自带的 `tests/coroutine/test_fault_class_dualmode.al`（含同型段）在
该组合下 3/3 致死；其双模式验证（并行 + 平态单 worker）未覆盖此组合。

## 复现要点（最小化）

前置段（状态依赖，不可省）：协程 A 内 spawn Boom 并 `.result` 观察（经 channel 回收结果）；
随后主协程 `a = co Boom(); b = co Boom(); waitAll([a, b])` → 单 worker+stress 下
waitAll 驱动期间致命逃逸。两个子协程**都**故障是必要条件（第二子为 OK 值时不复现，
`test_audit_wait_combinators.al` 同组合全绿旁证）。

## 根因方向（供红队参考）

单 worker legacy 泵在 stress 微切片下的故障分类：#96 引入的 observerDriveTarget_
包含标记在"泵轮询切片故障 → 句柄包含"与"观察驱动切片故障 → 重抛"之间的判定，
在该组合下（前置 coro-obs 改变了队列/pump 状态后）疑似失准——故障被分类为
"非观察驱动"走了无人观察记账/立即致命路径。对比：平态单 worker 同型通过，
说明分类逻辑对切片边界位置敏感（微切片改变 fault 相对 slice-end 的位置）。

## 复现载体

`tests/coroutine/test_fault_class_dualmode.al`（红方测试本体，该组合即复现）；
探针 combo：协程 A 观察段 + `waitAll([a, b])` 双 Boom 段（本单归档时以
probe96_combo.al 形态验证 0/3）。

## 修复方向

stress 微切片下重放 observerDriveTarget_ 的设置/恢复时序；或对单 worker
泵轮询切片统一包含化（与并行 deferred 契约对齐），观察者的 catch 仅由
观察驱动切片触发——消除对切片边界位置的依赖。
