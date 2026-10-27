# tofix_issue_204 — FULL 取证模式批量环泄漏：裁定改批量反边闭包 + 缓存策略收紧（红方处置）

- **状态**: tofix（落树待验收）
- **处置日期**: 2026-10-26

## 根因（采纳蓝军定案，三层复合）

1. **宽限机制**：unmarked + rc>0 对象连续 2 轮宽限后才进裁定——真环也要等第 3 轮。
2. **阈值棘轮死亡螺旋**：宽限期垃圾计入 liveCount → live 爆炸 → 阈值棘轮 → 轮次
   越稀 → cohort 越大。
3. **裁定预算整批弃权**（泄漏本体）：`verdictScanBudget_ = 64` 次全堆扫描被全体
   受害者共享；每个受害者的岛闭包最多花 16 次扫描，第 5 个受害者起预算耗尽 →
   每名超预算受害者直接 `KeepAlive`，且 `kSweepGraceKeep` 缓存使其**永不再裁**。
   cohort >> 64 时，64 名之后全体成员永久泄漏。

## 修复

### 1. 批量裁定（核心，`VM::SweepBatchIslandVerdicts`，lang/c/vm/core/gc_roots.cc）

替换逐受害者全堆扫描裁定（`SweepIslandVerdict`，已删除）：

- **一次反边全堆遍历**：经共享子遍历 `ForEachGcChild`（与 mark/环收集器同一边
  集合）为每个「unmarked 且非 interned」目标记录引用者（按目标分桶）。遍历一次
  O(heap+边)，替代逐受害者 ×16 次全堆扫描。
- **内存闭包逐连通分量裁定**（判定与 BFS 起点无关，逐分量走一次并 memoize）：
  - 持有者 `marked=true` → KeepAlive（mark 缺口族，确证存活）；
  - 闭包节点不在反边表（堆内无持有者，引用在 C++ 内存）→ KeepAlive（确证）；
  - 否则岛在 unmarked GC 持有者下完全闭合 → CycleCollectable。
- 旧的扫描预算 / 深度 5 / 扇入 32 上限是扫描经济性守卫（各自把 KeepAlive 缓存
  化）；闭包改为内存内 BFS 后无存在必要，一并移除——语义更准（深岛/宽扇入岛
  现在可判可收）。保留的唯一上限是反边构建总量（16M 边），超限本轮整批
  Ambiguous（下轮重裁）。
- 语义保守性：ForEachGcChild 与旧 `SweepLiveScanChildren` 面集合一致（多
  resultPinFor 一项）；仅经未遍历面持有的目标退化为 holder-less（KeepAlive，
  安全方向）。callable 槽的 GcPtr（定义模块弱背指针）两边都不计入——与旧扫描
  一致。
- 边际放宽（有意）：持有者 marked 的检测先于扇入溢出（旧代码溢出优先）——标记
  持有者是更强的确证，先检更准。

### 2. 缓存策略收紧（lang/c/vm/gc_full.cc 裁定 pass）

`SweepVerdict` 增加 `Ambiguous`（预算型弃权的新形态）：仅**确证** KeepAlive
（marked 持有者 / holder-less）缓存 `kSweepGraceKeep`；Ambiguous 不缓存——同一
受害者下轮重进裁定 pass 重裁。预算耗尽型「一次误判、永久泄漏」关闭。保守方向
不变：任何不确定都保留对象，重试可恢复。

### 3. 取证面顺带收口（lang/c/vm/gc_full.cc 首宽限普查）

首宽限普查的岛扫描上限（sweepLiveScanCap=8/轮）此前依赖 echo 预算先递增序号；
`AL_SWEEPLIVE_ECHO` 未设（默认 0）时序号永不递增 → 扫描门 `0 <= 8` 恒真 → 每个
首宽限受害者跑一次全堆岛扫描（MEM_DEBUG 取证轮分钟级膨胀的直接来源）。序号改为
逐受害者无条件递增，echo 与扫描门解耦——扫描按文档语义 bounded/round。

### 4. mem_monitor 免判口径（tests/gc/mem_suite/mem_monitor.al + run.sh）

- `<2s` 跳过分支（rss 短样本 / rss span / asan span 三处）附加轮次普查注记：
  `gc_stats_rounds` 由输出中的 `[GCSTATS]` 行计数（Monitor 解析合并输出，JSON
  存档，recompute 同源）。
- FULL 模式 + 零回收轮 → `(WARNING: FULL mode, zero reclaim rounds observed
  ...)`（跳过仍 PASS，但不再是无声豁免——「无轮即无回收」被显式记录）；
  轮次 > 0 → 注记 `N GC rounds observed`。
- run.sh 导出 `AL_GC_STATS=1`（rounds 观测的前提）。run.ps1 本就未设
  AL_GC_FULL（Windows 面既有分叉，不在本单范围）。
- **前置修复**：`GcStatsTrace` 门从 `MemDebugOn() && AL_GC_STATS` 放宽为
  `AL_GC_STATS`（lang/c/vm/gc.cc）——SPEC §24.4 对 `AL_GC_STATS` 的文档契约
  是「任意非空值启用」、未提 MEM_DEBUG 前置；旧实现使非取证会话的轮次观测不可
  能（monitor 计数为 0 的直接原因）。

## liveCount 棘轮复核（单内第三方向，定案：不改）

宽限期垃圾确实计入 liveCount_ 喂 `AdjustThreshold`。复核结论：棘轮的致死形态
是「垃圾永不释放 → live 单调棘轮」——其根因是本单第 3 层（预算耗尽缓存化）；
批量裁定使每轮 cohort 真实释放后，liveCount 回落、阈值自愈。改变 liveCount 口径
（如扣除宽限期对象）会触碰自适应阈值语义与既有阈值守卫
（test_gc_burst_threshold_cap 等），收益（缩短 2 轮宽限期的瞬时膨胀）不抵风险，
不实施。

## 验证（macOS arm64，release 构建）

- 200k 迭代语料（门内钉 AL_GC_THRESHOLD=5000，AL_GC_FULL=1）：修复前 3 轮
  `graced=62775/188595、freedTotal=0`、终态 live=301767（50k 探针）/ FAIL_LEAK
  627MB（门禁）；修复后轮次账本 `freedTotal=3642 → 267413`（第 3/4 轮批量释放，
  ambig=0），live 斜率收敛。
- 判定双面：
  - 快机（span 1.53s < 2s）：免判 PASS + 普查注记（`4 GC rounds observed`）；
  - 慢机模拟（AL_MEM_DEBUG=1 降速，span 9.7s，13 轮）：判斜率 →
    `growth settled before exit: tail mean drift 0.4MB <= limit 57.5MB` PASS。
    真实泄漏（修复前形态）斜率不收敛仍 FAIL_LEAK。
- mem_suite 门禁 **29/29**（此前 key_member FAIL_LEAK 627MB）。
- 全量门禁 4 轮 **1196+1173+261+43 全绿 0 失败**（本批修复后首次 mem_suite 回
  归通过集）。
- benchmark `--al-only --c-only`：53/53 正确性全过；gc_pause 167→154、
  gc_throughput 822→808、dict_get_set 2271→2259、list_append_pop 2200→2155、
  binop_int 220→220——全部持平或更优（噪声带），无回归。

## 残留与披露

- 短语料（<2s）在 FULL 模式下存在「在途 cohort」结构性延迟（2 轮宽限 × 轮次
  实际间隔）：exit 时未裁定 cohort 不再被误判为泄漏（免判 + 普查注记），慢机上
  判斜率由 tail-mean-drift 正确识别平台期。2s 边界两侧判定一致性由本次双面实测
  背书（1.53s 与 9.7s 同 PASS），但极端负载下仍建议蓝军验收时复跑确认。
- FULL 模式的裁定成本为每轮一次 O(heap) 反边遍历（替代原 64 次）；本轮 R4
  sweep 494ms@1M 堆——取证模式可接受，未再观测到分钟级卡顿。

## 问题单

`reviews/issues/issue_204_full_mode_verdict_budget_cycle_leak_20261025.md`。
