# tofix_issue_228 — CycleRound 补 retired-buffer drain（已修）+ cycle 门判定标定（已落地）

- **状态**: resolved（2026-10-29 全部落树并验收：drain `67cc4b4d`、trap 页归还 `f05b3fec`、freelist 扫描 gating `abeeeb65`、monitor 标定 `3eb556fd`）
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

## 根因（trap 页面，drain 后残余的第二层）

ASan 构建 `TrapOn()` 无条件为真：每次 Free 进隔离区而非 thread cache，
页只在 `ReleaseTrappedPages()` 归还——`Collect`/`DrainOnlyRound` 每轮调用，
`CycleRound` 漏调，页只增不减。

## 修复内容（lang/c/vm/gc_cycle.cc，CycleRound 步骤 1）

| 变更 | 说明 |
|---|---|
| `slab_.DrainDeferredFrees()` | 与 `DrainPendingDataReleases()` 并列，同一 barrier-quiesced 契约（每线程 park 于 quorum，无并发 attrs Find 中走）——`67cc4b4d` |
| `slab_.ReleaseTrappedPages()` | 同步骤并列——`f05b3fec`。实测 b96 页 89k → 1839 收敛，rc_* 93/119 页 |

伴随：`abeeeb65`——[SLABLIVE] 共享 freelist 驻留扫描（O(shared nodes)/轮）
gated 至 `AL_SLAB_FREELIST_SCAN=1`；[GCSTATS] 侧保留廉价手写 delta 计数
（fs_finalize b1 freelist ~1.3M 节点 × ~2000 轮曾主导该场景墙钟）。

实测：fs_finalize 退出崩溃消失（FAIL_CRASH → PASS）；rc_grow_drop /
rc_intrinsic_churn slabPages 1182/795 → 93/119、快速完成。

## 标定面（已落地）

cycle 门判定语义变化（issue #228 §3）：

- 候选 pin 延迟：两轮之间 purple 候选带收集器 pin，ALLOC_TRACE 的
  mid-cycle live 含未释放 pin 的候选——序列呈锯齿且幅度随相位 purple 速率
  增长（rc_grow_drop 实测 824→12126 后于相位切换回落），非泄漏；
- safe=false 岛重试：rc 快照失配岛整轮放弃（泄漏安全语义），重试窗抬高
  floor，后续干净轮收回；
- 根锚 census 延迟回收：根命中的数学判死节点保留——平台抬升而非持续
  斜率；`censusSaved`（[GCROUND]）持续非零 = 数学/根分歧事件信号。

落地（`3eb556fd`，mem_monitor.al）：ASan 判定主信号改判每轮 `[GCSTATS]`
轮末 live（pin 释放后的真工作集），running-max novelty 判泄漏——末 3 轮
连续新高（margin max(64, max/64)）才 FAIL；平台/相位台阶/呼吸回到既有
包络内即 PASS。`censusSaved` 非零轮数单列注记（信息面）。ALLOC_TRACE
floor/dip 斜率逻辑保留为无 stats / 短 span 场景的回退路径。

## 验收判据（已达标）

- mem_suite（cycle 门）fs_finalize / rc_grow_drop / rc_intrinsic_churn
  PASS（monitor 实测轮末包络有界：15230/21214 峰值均回落）；
- 标定后判定区分「真泄漏」与「延迟回收/重试呼吸」：全局容器增长对照
  FAIL（退出时 16 连续新高）、丢弃环对照 PASS、coro_lifecycle/
  coro_abandon/stress_heavy PASS（#227 修复 `28654ba4` 后帧平坦）；
- FULL 门（AL_MEM_SUITE_FULL=1）Collect 侧未动，行为不变。
