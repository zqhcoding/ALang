# tofix_issue_228 — CycleRound 补 retired-buffer drain（已修）与 cycle 门禁判定标定（已完成）

- **状态**: resolved（2026-10-29 全部合入主干并通过验收：drain `67cc4b4d`、trap 页归还 `f05b3fec`、freelist 扫描 gating `abeeeb65`、monitor 标定 `3eb556fd`）
- **登记日期**: 2026-10-29
- **关联**: issue `issue_228_cycle_round_drain_and_gate_calibration_20261029.md`；mem_suite 更换门禁的批次（run.sh 移除 AL_GC_FULL=1）

## 现象

cycle 门禁下的 mem_suite：fs_finalize FAIL_CRASH（exit 134），且 slabPages
单调爆炸（b96 桶 89k 页 ≈ 5.7GB，live 始终为 33 个对象）；rc_grow_drop /
rc_intrinsic_churn floor 膨胀，且跑速明显慢于 FULL 门禁。

## 根因（drain 缺口）

`GcCollector::Collect()`（FULL）与 `DrainOnlyRound()` 都调用
`slab_.DrainDeferredFrees()`，只有生产路径 `CycleRound()` 从不调用。retired
容器缓冲（SlabAlloc::DeferFree）因此不断堆积、得不到回收，槽位不回
freelist，分配器持续 carve 新页。自引入试删收集器的 6bd4a977 起该问题即已
存在；FULL 门禁掩盖了它（Collect 每轮都 drain）。

## 根因（trap 页面，drain 修复后残余的第二层）

ASan 构建 `TrapOn()` 无条件为真：每次 Free 都进隔离区而非 thread cache，
这些页只在 `ReleaseTrappedPages()` 归还。`Collect`/`DrainOnlyRound` 每轮调用
它，`CycleRound` 漏调，页只增不减。

## 修复内容（lang/c/vm/gc_cycle.cc，CycleRound 步骤 1）

| 变更 | 说明 |
|---|---|
| `slab_.DrainDeferredFrees()` | 与 `DrainPendingDataReleases()` 并列，同一 barrier-quiesced 契约（每线程 park 于 quorum，没有并发的 attrs Find 在进行），对应 `67cc4b4d` |
| `slab_.ReleaseTrappedPages()` | 同步骤并列，对应 `f05b3fec`。实测 b96 页 89k → 1839 收敛，rc_* 93/119 页 |

伴随提交：`abeeeb65` 把 [SLABLIVE] 共享 freelist 驻留扫描（每轮 O(shared
nodes)）改为由 `AL_SLAB_FREELIST_SCAN=1` 开关控制；[GCSTATS] 一侧保留廉价的
手写 delta 计数（fs_finalize 的 b1 freelist 约 1.3M 节点 × 约 2000 轮的扫描
曾主导该场景的墙钟时间）。

实测：fs_finalize 退出崩溃消失（FAIL_CRASH → PASS）；rc_grow_drop /
rc_intrinsic_churn slabPages 1182/795 → 93/119、快速完成。

## 判定标定（已完成）

cycle 门禁的判定语义发生了变化（issue #228 §3）：

- 候选 pin 延迟：两轮之间 purple 候选携带收集器 pin，ALLOC_TRACE 的 mid-cycle
  live 因此包含尚未释放 pin 的候选。序列呈锯齿形，幅度随该相位 purple 的产生
  速率增长（rc_grow_drop 实测 824→12126，随后在相位切换时回落），这不是泄漏；
- safe=false 岛重试：rc 快照失配的岛（对象成环结构）整轮放弃，这是泄漏安全的
  语义；重试窗口抬高了 floor，后续干净的轮次会收回；
- 根锚 census 延迟回收：被根命中、但按引用计数判定已死的节点会被保留。表现为
  平台抬升，而不是持续斜率。`censusSaved`（[GCROUND]）持续非零，就是引用计数
  判定与根可达性存在分歧的事件信号。

实施（`3eb556fd`，mem_monitor.al）：ASan 判定的主信号改为每轮 `[GCSTATS]` 的
轮末 live（pin 释放后的真实工作集）；泄漏用 running-max novelty 判定——最后
3 轮连续创新高（margin max(64, max/64)）才 FAIL；平台、相位台阶、呼吸回到既有
包络内即 PASS。`censusSaved` 非零的轮数单独注记（仅供参考）。ALLOC_TRACE 的
floor/dip 斜率逻辑保留下来，作为无 stats / 短 span 场景的备用路径。

## 验收判据（已达标）

- mem_suite（cycle 门禁）fs_finalize / rc_grow_drop / rc_intrinsic_churn
  PASS（monitor 实测轮末包络有界：15230/21214 两个峰值均回落）；
- 标定后的判定能区分「真泄漏」与「延迟回收/重试呼吸」：全局容器增长对照
  FAIL（退出时出现连续 16 个新高）、丢弃环对照 PASS、coro_lifecycle/
  coro_abandon/stress_heavy PASS（#227 修复 `28654ba4` 后帧曲线平坦）；
- FULL 门禁（AL_MEM_SUITE_FULL=1）的 Collect 一侧未改动，行为不变。
