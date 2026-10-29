# Issue #228 — [运行时 GC/中] cycle 轮缺少 retired-buffer drain（已修）+ cycle 模式 mem_suite 判定标定

- **分类**: 运行时（GC × cycle 收集器 × 分配器）/ 测试基建
- **风险**: **中**（drain 缺失使纯 RC churn 场景的 retired 缓冲滞留、分配器永久开新页——fs_finalize 实测 65k 页 / 4.2MB×64KB；标定面影响 cycle 门下的 sawtooth 场景判定）
- **日期**: 2026-10-29
- **状态**: resolved（drain 缺失部分：CycleRound 补 `slab_.DrainDeferredFrees()`；标定部分转入 mem_suite 换门批次跟进）

## 1. CycleRound 缺 drain（已修复）

`GcCollector::Collect()`（FULL）与 `DrainOnlyRound()` 都调用
`slab_.DrainDeferredFrees()`，唯生产路径 `CycleRound()` 从不调用（自
6bd4a977 引入试删收集器起）。后果：churn 下 retired 容器缓冲（SlabAlloc
DeferFree）无限滞留，槽位不回 freelist，分配器持续 carve 新页：

- fs_finalize：slabPages 89k（5.7GB）→ 补 drain 后 65k 仍偏高（第二层问题，
  见 §2），但退出崩溃消失（FAIL_CRASH → PASS）；
- rc_grow_drop / rc_intrinsic_churn：补 drain 后 1182/795 页、快速完成
  （此前 floor 膨胀 + 慢）。

修复：`CycleRound` 步骤 1（prune 前）与 `DrainPendingDataReleases()` 并列
调用 `slab_.DrainDeferredFrees()`——同一 barrier-quiesced 契约。

## 2. fs_finalize 残余页增长（open）

补 drain 后 b96 桶页仍单调增长（live 恒 33 对象），即 96 字节槽缓冲
（GcString 88B / List / attrs bucket）每迭代净滞留一个。AL_SLAB_VERIFY=2
无违例（freelist 帐面干净）。方向：fs 对象析构路径中某 96 字节 SlabAlloc
缓冲未进入 DeferFree 通道，或 finalizer 重入窗口的分配/释放错桶。

## 3. mem_suite cycle 门判定标定（随换门批次跟进）

cycle 门（mem_suite 移除 AL_GC_FULL=1）下判定语义变化：

- **候选 pin 延迟**：purple 候选在两轮之间带收集器 pin（+1），`[GCSTATS]`
  的 live 计数含未释放 pin 的候选——floor 随轮呼吸（rc_grow_drop 实测
  15277→5844 回落），非泄漏；
- **safe=false 岛重试**：rc 快照失配的岛整轮放弃（泄漏安全语义），
  churn 重窗口下连续重试抬高 floor，后续干净轮收回；
- **根锚 census 延迟回收**（本会话新增）：根命中的数学判死节点保留，
  表现为平台抬升而非持续斜率——censusSaved 计数（[GCROUND]）可区分。

monitor 标定方向：sawtooth 峰谷收敛判定替代尾部最小值斜率单判；
`censusSaved` 持续非零 = 数学/根分歧事件（真问题信号），应单列告警。

## 复现命令

```bash
bash tests/gc/mem_suite/run.sh        # cycle 门（AL_MEM_SUITE_FULL=1 换回 FULL）
# 单场景：
AL_CO_MN=1 AL_CO_MAXPROCS=1 AL_GC_THRESHOLD=5000 AL_GC_STATS=1 \
  AL_MEM_SUITE_CHURN_ITERS=60 AL_GC_ALLOC_TRACE_MS=10 \
  timeout 150 output/bin/al tests/gc/mem_suite/src/mem_fs_finalize.al
```
