# tofix_issue_228 — CycleRound 补 retired-buffer drain（已修）+ cycle 门判定标定（进行中）

- **状态**: tofix（红方修复落树待验收；标定面进行中）
- **登记日期**: 2026-10-29
- **关联**: issue `issue_228_cycle_round_drain_and_gate_calibration_20261029.md`；mem_suite 换门批次（run.sh 移除 AL_GC_FULL=1）

## 现象

cycle 门下 mem_suite：fs_finalize FAIL_CRASH（exit 134）且 slabPages 单调
爆炸（b96 桶 89k 页 ≈ 5.7GB，live 恒 33 对象）；rc_grow_drop /
rc_intrinsic_churn floor 膨胀且跑速显著慢于 FULL 门。

## 根因（drain 面）

`GcCollector::Collect()`（FULL）与 `DrainOnlyRound()` 都调用
`slab_.DrainDeferredFrees()`，唯生产路径 `CycleRound()` 从不调用——retired
容器缓冲（SlabAlloc::DeferFree）无限滞留，槽位不回 freelist，分配器持续
carve 新页。自 6bd4a977（试删收集器引入）起既有；FULL 门掩盖（Collect 每
轮 drain）。

## 修复内容（lang/c/vm/gc_cycle.cc，CycleRound 步骤 1）

| 变更 | 说明 |
|---|---|
| `slab_.DrainDeferredFrees()` | 与 `DrainPendingDataReleases()` 并列，同一 barrier-quiesced 契约（每线程 park 于 quorum，无并发 attrs Find 中走） |

实测：fs_finalize 退出崩溃消失（FAIL_CRASH → PASS，89k→65k 页仍有残余
增长——第二层问题见 issue #228 §2）；rc_grow_drop / rc_intrinsic_churn
slabPages 1182/795、快速完成。

## 标定面（进行中）

cycle 门判定语义变化（issue #228 §3）：

- 候选 pin 延迟：两轮之间 purple 候选带收集器 pin，`[GCSTATS]` live 含
  未释放 pin 的候选——floor 随轮呼吸（rc_grow_drop 15277→5844 回落），
  非泄漏；
- safe=false 岛重试：rc 快照失配岛整轮放弃（泄漏安全语义），重试窗抬高
  floor，后续干净轮收回；
- 根锚 census 延迟回收：根命中的数学判死节点保留——平台抬升而非持续
  斜率；`censusSaved`（[GCROUND]）持续非零 = 数学/根分歧事件信号。

monitor 标定方向：sawtooth 峰谷收敛判定替代尾部最小值斜率单判；
`censusSaved` 持续非零单列告警。

## 验收判据

- mem_suite（cycle 门）fs_finalize / rc_grow_drop / rc_intrinsic_churn PASS；
- 标定后 coro_lifecycle/coro_abandon/stress_heavy 的判定区分「真泄漏
  （#227 车道）」与「延迟回收/重试呼吸」；
- FULL 门（AL_MEM_SUITE_FULL=1）行为不变（Collect 侧未动）。
