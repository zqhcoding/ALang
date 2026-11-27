# Issue #108: [协程/中] #96 残留：单 worker + stress 下，前置的协程观察步骤使 waitAll 带着两个故障逃逸

- **分类**: 协程运行时（单 worker legacy 路径 × AL_CO_SCHED_STRESS 组合）
- **风险**: **中**（默认的三个测试模式——并行、单 worker、stress——都不命中该组合，扩展测试矩阵后才发现）
- **日期**: 2026-09-29
- **状态**: resolved（2026-09-30 审计方验收通过，见 `tofix_issue_108_resolved.md`；根因是故障分类标记的异常路径泄漏，
  macOS 的常规模式与 Windows 的单 worker+stress 组合是同一个原因）

## 现象（实测，macOS arm64 release，取修复批次的 HEAD 提交）

| 模式 | `probe96_combo.al`（前置协程观察段 → waitAll 双故障） |
|---|---|
| 默认并行 | 3/3 通过 |
| AL_CO_MAXPROCS=1 | 3/3 通过 |
| AL_CO_SCHED_STRESS=on | 3/3 通过 |
| **AL_CO_MAXPROCS=1 + AL_CO_SCHED_STRESS=on** | **0/3 致命**（故障按"无人观察"渲染后进程退出，观察者的 try 没有机会介入） |

开发方修复批次自带的 `tests/coroutine/test_fault_class_dualmode.al`（其中也含同类用例段）在
该组合下 3/3 全部致命；它的双模式验证（并行与常规单 worker）没有覆盖这个组合。

## 复现要点（最小化用例）

前置代码段（依赖状态，不能省略）：协程 A 内 spawn（启动）Boom 并用 `.result` 观察（结果经 channel 回收）；
随后主协程执行 `a = co Boom(); b = co Boom(); waitAll([a, b])`，单 worker+stress 下
waitAll 运行期间致命故障逃逸。两个子协程**都**故障是必要条件（第二个子协程返回 OK 值时不复现，
`test_audit_wait_combinators.al` 在同一组合下全部通过可作为旁证）。

## 根因方向（供开发方参考）

单 worker legacy 泵在 stress 微切片下的故障分类：#96 引入的 observerDriveTarget_ 标记，
用于在"泵轮询切片故障 → 句柄包含"与"观察驱动切片故障 → 重抛"之间做判定，
该组合下（前置的协程观察段改变了队列/pump 状态之后）疑似判定失准：故障被分类为
"非观察驱动"，走了无人观察记账和立即致命的路径。对比：常规模式下单 worker 的同类用例通过，
说明分类逻辑依赖故障落在切片边界的位置（微切片改变了故障相对 slice-end 的位置）。

## 复现载体

`tests/coroutine/test_fault_class_dualmode.al`（开发方测试本体，该组合即可复现）；
探针 combo：协程 A 观察段 + `waitAll([a, b])` 两个 Boom 都故障的段（本工单归档时
以 probe96_combo.al 形态验证为 0/3）。

## 修复方向

stress 微切片下重放 observerDriveTarget_ 的设置/恢复时序；或者对单 worker
泵轮询切片统一做包含化处理（与并行模式的 deferred 契约对齐），观察者的 catch 仅由
观察驱动切片触发，以此消除对故障相对切片边界位置的依赖。
