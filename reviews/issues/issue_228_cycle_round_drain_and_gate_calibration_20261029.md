# Issue #228: [运行时 GC/中] cycle 轮缺少 retired-buffer drain（已修）+ cycle 模式 mem_suite 判定标定

- **分类**: 运行时（GC × cycle 收集器 × 分配器）/ 测试基建
- **风险**: **中**（drain 缺失使纯 RC churn 场景的 retired 缓冲长期不释放、分配器永久开新页——fs_finalize 实测 65k 页 / 4.2MB×64KB；标定影响 cycle 门下的 sawtooth 场景判定）
- **日期**: 2026-10-29
- **状态**: resolved（2026-11-07 审计方复核确认：drain/trap 页归还/扫描 gating/monitor 标定四变更在树；cycle 门 mem_suite fs_finalize/rc_grow_drop/rc_intrinsic_churn PASS（本轮 29/29））


## 1. CycleRound 缺 drain（已修复）

`GcCollector::Collect()`（FULL）与 `DrainOnlyRound()` 都调用
`slab_.DrainDeferredFrees()`，唯生产路径 `CycleRound()` 从不调用（自
6bd4a977 引入试删收集器起）。后果：churn 下 retired 容器缓冲（SlabAlloc
DeferFree）无限堆积不回收，槽位不回 freelist，分配器持续 carve 新页：

- fs_finalize：slabPages 89k（5.7GB）→ 补 drain 后 65k 仍偏高（第二层问题，
  见 §2），但退出崩溃消失（FAIL_CRASH → PASS）；
- rc_grow_drop / rc_intrinsic_churn：补 drain 后 1182/795 页、快速完成
  （此前 floor 膨胀 + 慢）。

修复：`CycleRound` 步骤 1（prune 前）与 `DrainPendingDataReleases()` 并列
调用 `slab_.DrainDeferredFrees()`——同一 barrier-quiesced 契约。

## 2. fs_finalize 残余页增长（已修复）

补 drain 后 b96 桶页仍单调增长（live 始终为 33 对象，实测 65k 页）。定案：
ASan 构建下 `TrapOn()` 无条件为真——每次 Free 进隔离区（quarantine）而非
thread cache，页只在 GC 轮的 `ReleaseTrappedPages()` 归还；`Collect`/
`DrainOnlyRound` 每轮都调用，**`CycleRound` 同样漏调**——cycle 门 ASan 运行
页只增不减（fs_finalize 53k→89k 页、live 24 槽）。

修复：`f05b3fec`（CycleRound 步骤 1 补 `slab_.ReleaseTrappedPages()`，与
drain 同一 barrier-quiesced 契约）。实测 b96 页 89k → 1839 收敛，rc_grow_drop
/ rc_intrinsic_churn 93/119 页，退出干净。

伴随修复：`abeeeb65`——[SLABLIVE] 的共享 freelist 驻留扫描为
O(shared nodes)/轮（fs_finalize b1 freelist ~1.3M 节点 × ~2000 轮），曾主导
该场景墙钟；改为 `AL_SLAB_FREELIST_SCAN=1` 显式开启，[GCSTATS] 侧只保留
廉价的手写 delta 计数与 TLS cache lens。

## 3. mem_suite cycle 门判定标定（已落地）

cycle 门（mem_suite 移除 AL_GC_FULL=1）下判定语义变化：

- **候选 pin 延迟**：purple 候选在两轮之间带收集器 pin（+1），ALLOC_TRACE
  的 mid-cycle live 计数含未释放 pin 的候选——序列呈锯齿，且幅度随各相位
  的 purple 速率增长（rc_grow_drop 实测 824→12126 爬升后于相位切换回落），
  非泄漏；
- **safe=false 岛重试**：rc 快照失配的岛整轮放弃（泄漏安全语义），
  churn 重窗口下连续重试抬高 floor，后续干净轮会将其收回；
- **根锚 census 延迟回收**：根命中的数学判死节点保留，表现为平台抬升
  而非持续斜率——censusSaved 计数（[GCROUND]）可区分。

落地（`3eb556fd`，mem_monitor.al）：改判每轮 `[GCSTATS]` 轮末 live（pin
释放后的真工作集，无锯齿），以 running-max novelty 判泄漏——泄漏在退出时
仍在创轮末新高（末 3 轮须连续新高、margin max(64, max/64)）；平台/相位台阶/
呼吸都回到既有包络内。`censusSaved` 非零的轮数单独列出并注明，只作为信息，不据此定罪。
双向验收：rc_grow_drop / rc_intrinsic_churn / cycle_string_leaves 翻绿；
全局容器增长对照 FAIL（退出时 16 连续新高）、丢弃环对照 PASS（收集器正常
回收不被判呼吸）。

## 复现命令

```bash
bash tests/gc/mem_suite/run.sh        # cycle 门（AL_MEM_SUITE_FULL=1 换回 FULL）
# 单场景：
AL_CO_MN=1 AL_CO_MAXPROCS=1 AL_GC_THRESHOLD=5000 AL_GC_STATS=1 \
  AL_MEM_SUITE_CHURN_ITERS=60 AL_GC_ALLOC_TRACE_MS=10 \
  timeout 150 output/bin/al tests/gc/mem_suite/src/mem_fs_finalize.al
```
