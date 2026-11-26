# Issue #105 — [协程/中] 并行设计的压力复现用例在单 worker 模式崩溃/挂死

- **分类**: 协程运行时（单 worker 遗留路径）/ 测试基础设施
- **风险**: **中**（两个 always-on 回归守卫在 AL_CO_MAXPROCS=1 下段错误或永久挂死；单 worker 选择的 select 撕除与 spawn 链路径存在未覆盖缺陷）
- **日期**: 2026-09-28
- **状态**: resolved（2026-10-01 蓝军验收通过，`tofix_issue_105_resolved.md`；单 worker select 覆盖以缩放守卫 `test_co_channel_select_churn_scaled.al` 常驻）

## 现象

- `tests/coroutine/test_channel_select_timeout_uaf.al` + `AL_CO_MAXPROCS=1`：
  **SIGSEGV(139)** 或挂死(124)，多次运行两种结局交替（基线同现）。该用例的 UAF 复现
  目标是 worker 线程上的 ChannelSelectTimerCb 竞态——单 worker 路径上 select 的拆除
  （selectState delete 握手 + 定时器回收）从未在该模式验证
- `tests/coroutine/test_co_mn_spawn_chain.al` + `AL_CO_MAXPROCS=1`：永久挂死(124)。
  两代 spawn 链 + channel 汇报的协调结构在单 worker 驱动下停摆

## 根因方向

单 worker 的 pump 与并行 worker 的调度路径不同（无 sched 队列、readyQueue_ 直接驱动、
yield 后的轮转位置不同）；select 定时器拆除与 spawn 链唤醒在单 worker 路径的
所有权/回收语义需要独立审计。建议随单 worker 专项（issue #95/#96 的遗留路径）处置。

## 复现测试

`AL_CO_MAXPROCS=1 timeout 30 output/bin/al tests/coroutine/test_channel_select_timeout_uaf.al`（139/124 交替）；
`AL_CO_MAXPROCS=1 timeout 30 output/bin/al tests/coroutine/test_co_mn_spawn_chain.al`（124）。
