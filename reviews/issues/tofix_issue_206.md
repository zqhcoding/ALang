# tofix_issue_206 — 环收集器轮次安全检查投毒：幸存者清除投机销毁旗标（红方处置）

- **状态**: tofix（落树待验收）
- **处置日期**: 2026-10-26
- **关联**: #202（同一提交：`CycleRound` 成员判定的 O(n²) 线性扫描改哈希集合——
  本单附带观察项、#202 的修复方向本体）

## 根因（采纳蓝军定案）

`GcUnrefImpl`（lang/c/vm/gc.h）在轮内（`SweepInProgress()`）unref 的 fetch_sub
**之前**投机置位 `kDestroyDeferredFlag`（设计意图：让 FULL 走查与环收集轮在 rc
掉零前看见 claim、把销毁留给 EndSweep 排水）。该旗标只对 `prevRc == 1`（本次
递减真的触发延迟销毁）的对象有意义，但对 `prevRc > 1` 的幸存者从不清除——
speculative 置位变成永久污点。

`CycleRound` 轮尾对 processed 条目执行 `GcUnrefNoCandidate`（候选 pin 释放，
运行在 sweeping 窗口内），对全部 processed 条目（含幸存环岛成员）批量置位
claimed。下一轮 `visit()` 读到 `claimed=true` → liveness 判死 → 进入 island，
但 safe 检查 `if (n.claimed || …) safe=false` → 整岛放弃回收。「漏收可恢复、
错收即崩溃」的保守设计被持久旗标变成「一次失败、永久泄漏」：每轮轮尾继续
污染新 cohort，泄漏逐轮累积。R1 成功、R2 起全失败的原因：R1 的候选从未经历
轮内 unref（无前轮）。

## 修复

`GcUnrefImpl` 在 fetch_sub 之后，对幸存者（`prevRc != 1`）清除投机旗标：

```cpp
if (gc.SweepInProgress() && prevRc != 1) {
  h->sweepGrace.fetch_and(~kDestroyDeferredFlag, std::memory_order_relaxed);
}
```

语义论证：EndSweep 的排水队列（`deferredFrees_`）本身不读旗标（指针直入直出），
延迟销毁对象的旗标随对象死亡，无需在排水处清理；FULL 模式三处旗标读取
（rc==0 && claim 判定、候选资格、KeepAlive 语义）只关心「本轮内 rc 是否在走查
期间掉零」——幸存者清除不影响该语义。置位与清除按各自 unref 的
set→decrement→(clear) 配对，并发 interleaving 下最后完成者的语义一致。

## 附带修复（同提交，#202 修复方向）

`CycleRound`（lang/c/vm/gc_cycle.cc）两处 O(n²) 成员判定改哈希集合：

1. safe 交叉检查的 `isSnapshot`（原对 island 成员逐个线性扫 `processed`）；
2. 轮尾 pin 释放的 `inIsland` 跳过分支（原对 processed 逐个线性扫 `island`）。

lex-churn 场景单轮 island/processed 可达 ~64k 成员，嵌套扫描使轮次二次方化
（ASan 插桩放大约 20×）。改 `std::unordered_set`（processedSet 构建期同序
插入、islandSet 由 island 向量构造），判定语义不变（`processed` 全部元素已过
epoch 校验，原 `entry.epoch == epoch` 条件恒真）。

## 验证（macOS arm64，release 构建）

- 守卫 `tests/gc/test_gc_cycle_round_reclaim.al`：修复前 lastLive=331462（RED），
  修复后 `rounds=3 lastLive=59`（O(1)），rc=0。
- 轮次账本（`AL_MEM_DEBUG=1 AL_GC_STATS=1`，
  mem_gc_cycle_key_member 200k 迭代，默认 cycle 模式）：修复前 R1 收 8454、
  R2 起 `freedTotal=0`；修复后每轮 `freedTotal=8680/111520/118827/112869/…`
  全部非零，无累积。
- O(n²) 消除实测：111k 节点单轮 mark 相位 85ms（修复前蓝军实测 2.3s@128k）。
- 聚焦回归：`tests/run.sh --only gc` 40/40 × 3 轮全绿（main/single-worker/
  gc-stress）。
- 全量门禁：4 轮 1195+1173+261+43，唯一失败 = gc/mem_suite 的
  gc_cycle_key_member FAIL_LEAK——该面是 **#204**（FULL 取证模式裁定预算，
  mem_suite 钉 AL_GC_FULL=1），与本单（cycle 默认模式）不同机制，随 #204
  修复闭环。
- benchmark 同窗 A/B（stash 对照，`--al-only --c-only`）：gc_pause 162→167、
  gc_throughput 816→822、dict_get_set 2276→2271、list_append_pop 2159→2200、
  set_member 949→965、closure_capture 295→306、type_call 234→240、
  try_catch_hot 232→239、class_instantiate 1144→1166、char_at 2164→2198、
  binop_int 222→220、arithmetic/heavy 37→36——全部在单次运行抖动带内
  （同树两次运行 gc_pause 即有 158↔167 漂移），无确定性回归；53/53 正确性
  全过。

## 问题单

`reviews/issues/issue_206_cycle_round_claim_flag_poison_20261025.md`。
