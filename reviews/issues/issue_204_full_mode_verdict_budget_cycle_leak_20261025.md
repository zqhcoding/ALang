#204 — [vm/gc/高] FULL 诊断模式批量环泄漏：裁定预算 64 × 宽限 2 轮 × 阈值棘轮恶性循环；mem_suite <2s 跳过判定漏洞掩盖同族用例

- **类别**：VM 运行时（GC 标记-清除诊断模式 `AL_GC_FULL=1` / mem_suite 泄漏判定）
- **风险**：**高**。mem_suite 的泄漏判定在 AL_GC_FULL=1 强制的 FULL 模式下运行，单轮宽限
  到期的大批环内不可达对象（受害者数量远超 64）被整批 KeepAlive 缓存、永不回收：
  `gc_cycle_key_member` 于 2026-10-25 门禁 FAIL_LEAK 627MB；同族 `gc_cycle_basic/self/mixed`
  同样泄漏，但靠 <2s 跳过判定的漏洞逃过检测，其历史 PASS 依赖机器负载，判定不可信
- **日期**：2026-10-25
- **状态**: resolved（2026-10-27 审计方验收通过：mem_suite 29/29 双平台门禁 key_member FAIL→PASS；状态行 2026-11-16 审计对齐）

## 观测行为（实测，HEAD 2bb77e7a，AL_GC_FULL=1）

`mem_gc_cycle_key_member.al`（200k 迭代 × 三种环形态）单跑诊断：

```
[GCSTATS] live=101946  …（3 轮，live 101k → 304k → 914k 单调爆炸）
[GCSTATS] live=304203
[GCSTATS] live=914510   slabPages=4729
```

判定：FAIL_LEAK（627014kB not released，斜率 154.7kB/sample 不收敛）。50k 迭代
探针：2 轮，`graced=62775 / 188595`，`freedTotal=0`，最终 live=301767。

## 根因（三层复合，定案）

1. **宽限机制**（`e56d0132`）：unmarked 且 rc>0 的对象要连续宽限 2 轮才进入裁定
   （SweepPhase，gc_full.cc:296-318），真环也要等到第 3 轮。
2. **阈值棘轮恶性循环**：`AdjustThreshold`（live × 2.0）把宽限期的待回收对象计入
   live → live 爆炸 → 阈值只升不降地棘轮上移（101k→202k→608k→1.8M）→ 回收轮次越来越
   稀 → 单轮 cohort（单轮内到期待裁定的对象批）越来越大。与第 1 条叠加，待回收对象
   永远追不上宽限加裁定的节奏。
3. **裁定预算整批放弃**：`verdictScanBudget_ = 64`（gc_full.cc:163，且每次裁定仍是全堆
   `ForEachHeapObject` 扫描）——单轮宽限到期的受害者（本例 ~90 万）远超 64，
   预算耗尽后每一名受害者都被直接 `KeepAlive`（gc_roots.cc:1428-1429），且
   `kSweepGraceKeep` 缓存（gc_full.cc:364-365）使其永不再裁。前 64 个之后的全体
   成员就是永久泄漏。

**mem_suite 的判定漏洞（掩盖机制）**：`mem_monitor.al` 对 span 小于 2s 的用例跳过斜率
判定（"short process: warmup ramp dominates, RSS slope not judged"）。
`gc_cycle_basic/self/mixed`（50k 迭代、跑得快）同样一轮回收都不触发（单跑实测
0 轮）即整体泄漏，但因 <2s 跳过判定而 PASS。历史门禁中 key_member 的 PASS/FAIL 随
机器负载翻转：负载高 → 分配率低 → 100ms 间隔限流下轮次更密、cohort 更小 →
在裁定预算内 → 全部回收；空载快机 → 阈值主导、cohort 巨大 → 预算耗尽 →
全部漏掉。2026-10-24 门禁的"mem_suite 29/29"就是这种负载侥幸。

## 修复方向（开发方参考）

- 裁定预算按受害者规模缩放（如 `max(64, victims/k)`），或改为 SCC/批次裁定；
  预算耗尽的受害者不缓存 KeepAlive（下轮重裁），缓存只应授予确证
  「C++ 持有」的个体。
- 宽限期对象是否计入 `liveCount`（喂给 AdjustThreshold）需复核：把「待裁定
  回收的对象」当 live 喂阈值，是棘轮上移的直接驱动力。
- mem_monitor 的 <2s 跳过判定，以及 span 恰在 2s 边界时 PASS/FAIL 翻转的问题：
  免判条件应结合「是否触发过回收轮」。无轮即无回收，斜率判定应保留，或至少告警。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §22.5（「标记-清除（Mark-Sweep，诊断模式）……回收
  所有不可达对象（含循环引用）」——当前实现对批量环不成立）
- §24.2（AL_GC_THRESHOLD/自适应阈值/gcMaxThreshold 可调参数）

## 源码证据

- `lang/c/vm/gc_full.cc:163`（`verdictScanBudget_ = 64`）、`:296-318`（宽限）、
  `:364-365`（KeepAlive 缓存）
- `lang/c/vm/core/gc_roots.cc:1428-1451`（预算耗尽 → KeepAlive；`holders.empty()`
  → KeepAlive）
- `tests/gc/mem_suite/mem_monitor.al`（span < 2s 免判）

## 复现

```bash
# FULL 模式泄漏（本单主体）：
AL_GC_FULL=1 AL_CO_MAXPROCS=1 AL_CO_MN=1 AL_MEM_DEBUG=1 AL_GC_STATS=1 \
  output/bin/al tests/gc/mem_suite/src/mem_gc_cycle_key_member.al 2>&1 | grep -E "GCSTATS|GCROUND"
# 免判漏洞（basic 同样 0 回收轮但判 PASS）：
AL_GC_FULL=1 AL_CO_MAXPROCS=1 AL_CO_MN=1 AL_MEM_DEBUG=1 AL_GC_STATS=1 \
  output/bin/al tests/gc/mem_suite/src/mem_gc_cycle_basic.al 2>&1 | grep -c GCSTATS   # = 0
# 门禁面：bash tests/run.sh --fresh → gc/mem_suite FAIL（gc_cycle_key_member FAIL_LEAK）
```

## 与 #206 的关系

两单观察到同一现象（环内对象不回收），机制不同：#206 是生产默认（cycle 模式）下
轮次安全检查被投毒的问题（已附验证修复）；本单是诊断模式（FULL）下宽限、裁定预算、
阈值棘轮三者叠加的泄漏。mem_suite 固定 AL_GC_FULL=1，其 FAIL 由本单负责；#206 的
守卫（test_gc_cycle_round_reclaim.al）覆盖默认模式的场景。两单都修复后，
mem_suite 才能回到 29/29。
