#206 — [vm/gc/致命] 环收集器轮次安全检查被持久化的 kDestroyDeferredFlag 投毒：首轮之后所有环岛永久泄漏

- **类别**：VM 运行时（GC 环收集器默认路径 / safepoint 轮内引用计数语义）
- **风险**：**致命**（生产默认收集器——候选式环收集器——在第二次及以后的收集轮中识别出环岛但拒绝回收，引用环工作负载的 RSS 随分配量线性无限增长；mem_suite `gc_cycle_key_member` 在 2026-10-25 全量门禁主轮 FAIL_LEAK 627MB 即本缺陷在 FULL 模式的姊妹面，见 #204）
- **日期**：2026-10-25
- **状态**: resolved（2026-10-27 蓝军验收通过：RED 守卫 ×3 门禁轮全绿、lastLive 59；状态行 2026-11-16 审计对齐）

## 观测行为（实测，HEAD 2bb77e7a 纯净构建）

最小复现（守卫 `tests/gc/test_gc_cycle_round_reclaim.al`，自孵化 + GCSTATS 解析）：
3 轮收集，`lastLive=331462`——首轮回收全部环岛，第二轮起 `island` 全量识别但
`freedTotal=0`，live 计数逐轮爆炸（131k → 243k → 331k → …）。50k 迭代探针
（`AL_MEM_DEBUG=1 AL_GC_STATS=1`）轮次账本：

```
[GCROUND] kind=collect freedTotal=8454  cands=5289  visited=8462  island=8454   ← R1 全收
[GCROUND] kind=collect freedTotal=0     cands=80883 visited=129413 island=129405 ← R2 起全漏
[GCROUND] kind=collect freedTotal=0     cands=60794 visited=97272  island=97264
```

取证构建（safe 检查加诊断输出，已还原）给出决定性指纹——失败成员的 rc 记账
自洽（`nRc=1 rcNow=2 pinned=1`），唯一失败条件是 **`claimed=1`**：

```
[CYCLESAFE] unsafe member=0x10b6eb410 type=0 claimed=1 nRc=1 rcNow=2 pinned=1 isSnapshot=1
[CLAIMSET]  obj=0x10b6eb410 type=0 prevRc=5 trackCandidate=0   ← 同一对象，轮内 NoCandidate unref
```

## 根因（定案）

1. `GcUnrefImpl`（lang/c/vm/gc.h:2085-2088）在 **任何** 轮内 unref（`SweepInProgress()`）
   的 fetch_sub **之前**投机置位 `kDestroyDeferredFlag`（设计意图：让 FULL 走查在 rc
   掉零前看见 claim、把销毁留给 EndSweep 排水）。
2. 该旗标只对 `prevRc == 1`（本次递减真的触发延迟销毁）的对象有意义；**对
   `prevRc > 1` 的幸存者从不清除**——speculative 置位变成了永久污点。cycle 模式下
   没有任何清除路径（FULL 的 mark 清零 `sweepGrace.store(0)` 不在 cycle 轮内运行）。
3. `CycleRound` 轮尾（lang/c/vm/gc_cycle.cc:369-381）对 processed 条目执行
   `GcUnrefNoCandidate`（候选 pin 释放）——**运行在 `sweeping_=true` 窗口内**，且
   `safe=false` 时 `inIsland` 跳过分支整体失效（`if (safe)` 包裹），对**全部**
   processed 条目（含幸存环岛成员）批量置位 claimed。
4. 下一轮 `visit()` 读到 `claimed=true` → liveness 判死（`n.alive = !n.claimed && …`）
   → 进入 island，但 safe 检查 `if (n.claimed || …) safe=false` → **整岛放弃回收**。
   「漏收可恢复、错收即崩溃」的保守设计被持久旗标变成「一次失败、永久泄漏」的
   死循环：每轮的轮尾继续污染新 cohort，泄漏逐轮累积。

R1 成功、R2 起全失败的原因：R1 的候选从未经历过轮内 unref（无前轮）；R1 轮尾对
幸存者（当次迭代在途对象等 ~8 个 processed 幸存条目）置位 claimed，它们随后死亡
进入 R2 的 island → R2 失败 → R2 轮尾污染全场 → 级联。

## 修复方案（蓝军已验证）

`GcUnrefImpl` 在 `fetch_sub` 之后，对幸存者清除投机旗标（一行语义修复）：

```cpp
const uint64_t prevRc = h->refcount.fetch_sub(1, std::memory_order_acq_rel);
if (gc.SweepInProgress() && prevRc != 1) {
  // The speculative claim above only matters when this decrement actually
  // defers the destroy (rc reaching zero inside the round); a surviving
  // decrement must clear it again or the flag persists forever and
  // poisons every later cycle-round safety check.
  h->sweepGrace.fetch_and(~kDestroyDeferredFlag, std::memory_order_relaxed);
}
```

蓝军实验构建（该补丁 + 诊断，验证后已 `git checkout` 还原并重建纯净二进制）：
同一 50k 探针 `freedTotal=8272 / 128294 / 126202 / …`，终态 `live=16`（O(1)），
泄漏完全消失。FULL 模式不随本补丁痊愈（独立缺陷 #204）。

附带观察（非阻塞）：修复后单轮 mark 相位 ~2.3s@128k 节点——`isSnapshot`/`inIsland`
对 `processed`/`island` 的嵌套线性扫描（gc_cycle.cc:297/359）在大岛场景 O(n²)，
建议红方修复时一并换哈希集合。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §22.5（「候选式环收集器（默认收集器）……只回收
  refcount>0 的成环岛」——当前实现违反该承诺：第二轮起不再回收）
- §13.6/§24.4（safepoint 屏障轮语义）

## 源码证据

- `lang/c/vm/gc.h` `GcUnrefImpl`（claim 投机置位，无幸存者清除）
- `lang/c/vm/gc_cycle.cc` `CycleRound`（`n.claimed` 判死 + safe 检查 + 轮尾
  `GcUnrefNoCandidate` 全量释放）

## 复现

```bash
# 守卫（RED，断言 live 应回落 O(1)）：
timeout 400 output/bin/al tests/gc/test_gc_cycle_round_reclaim.al
# 轮次账本取证：
AL_MEM_DEBUG=1 AL_GC_STATS=1 output/bin/al tests/gc/mem_suite/src/mem_gc_cycle_key_member.al 2>&1 | grep GCROUND
#（mem_suite 该用例另因 #204 在 FULL 模式泄漏；cycle 默认模式的泄漏由上面两条直接钉死）
```
