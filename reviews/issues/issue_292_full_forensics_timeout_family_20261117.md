# Issue #292: [gc/门禁] GC Full-Forensics 轮 8 项测试 480s 超时不返回（只在 full+stress 组合下不收敛）：SWEEPKEEP 成片报「holder island rooted outside the mark roots」，#281 的签名在大规模 churn 形态重现

- **分类**: 运行时（FULL 门禁的收敛判定 × 大规模 churn（反复创建并丢弃对象）形态 × 门禁自身的能力）
- **风险**: **中**。GC Full-Forensics 这一门禁轮里 8/72 项测试都是 ~480s 超时（整轮耗时 60m31s，
  其中绝大部分是等待超时）。这一轮是 FULL 现场采集门禁的常驻检查项，目前在 ASan 构建上
  实际上没法用。其余五轮（主轮/单 worker/强制并行/GC stress/GC cycle）同一批全部通过，
  说明这个现象和模式高度相关，只有 full-forensics 会出。生产的 rc/cycle 路径不受这一轮影响，
  但 FULL 模式的收敛正确性在 ASan 这一维度上失去了验证能力；mem_suite 在慢构建上出现的
  同签名预算失败（见下）说明这不是轮内的随机干扰。
- **日期**: 2026-11-17（审计方在 2026-11-16 审计轮的门禁检查中发现，fix `f57d8f28` 前后各测一遍）
- **状态**: **resolved（2026-11-25 结束）**——扫描成本的修复 `f94f91ce2` 之后，gc 类目六种模式的
  轮次 72/72 全部通过（Full-Forensics 轮从 60m31s/8 项超时变成 6m43s 零超时，ASan 构建实测）。
  主要原因是现场采集扫描的预算按轮重置：在不收敛的 keep 形态下，同一个岛（VM 内的成环
  结构）会被重扫几百轮，每轮遍历整个堆并写大量 stderr，把轮预算耗光。扫描预算改成按进程
  生命周期计一次之后，轮次按自然耗时完成。**原先剩余的开放项已全部关闭（2026-11-25）**：
  mem_suite 慢构建下的预算项按同一口径复测 29/29 全部通过（deep_return_forest /
  intern_key_escape 都 PASS，live 的上界保持有界），而且整个过程一行 SWEEPKEEP 都没有输出，
  「holder island rooted outside the mark roots」成片不收敛的现象在 mem_suite 形态下也
  消失了（与 #268 最后一轮全面核查的结论一致：持有这些对象的边已经被当前的根枚举和
  引用计数记录完整覆盖）。方向②（持有链计数与 #268 合并）由 #268 的收尾阶段实质完成
  （rcAudit 覆盖全部记账，ACCT 能点名具体持有者）；方向①（把持有者不可达的岛降级判死）
  对现存形态已经没有作用对象（不再有不收敛的岛），keep 始终为真的语义维持原设计，
  并在本单记录。

## 观测行为（实测，macOS arm64 ASan 构建）

1. fix `f57d8f28` 之前（HEAD c381833c）跑全量七模式轮：GC Full-Forensics 轮
   73 项里有 7 项 480s 超时（60m48s）；mem_suite `deep_return_forest`
   FAIL_BUDGET（602s / 84 轮 / 峰值 RSS 10.5GB），stderr 里成片
   `[SWEEPKEEP] cls=list rc=1 kept: holder island rooted outside the mark roots`
   共 307.9 万个对象（#281 修复之后，同样签名的现象在 list-churn 形态以更大的规模重现）；
   `intern_key_escape` FAIL_BUDGET（600s / 92 轮 / 峰值 11.2GB）。这两项在
   2026-11-11 的 ASan 门禁（mem_suite 18/19）里都是 PASS，所以是本窗口的回归。
2. fix `f57d8f28` 之后（审计方聚焦复验 `--only gc` 六模式轮）：主轮/单 worker/
   强制并行/GC stress/GC cycle 五轮 71-72/72 全部通过（#289 修的那些问题都转为通过），
   Full-Forensics 轮 64/72，同族 8 项全都还在超时：
   `test_gc_coro_cancel_frame_churn / test_gc_closure_container_churn /
   test_gc_module_mode_matrix / test_gc_slab_cache_walk_select_cancel /
   test_gc_mn_channel_forin_park / test_gc_list_method_receiver_park_churn /
   test_gc_mn_send_park_forin / test_gc_coro_rethrow_queue_ref`
   ——都是「只有 Full-Forensics 轮失败、其余轮通过」这种跨轮不一致的形态
   （runner 的 Final Summary 一致性一节逐项有记录）。`test_gc_module_rc_audit`
   在前三轮的失败是 #290 遗留的、已提交的 expected-red（严格的引用计数记录断言，单内已注明），
   与本族无关。

## 影响

- FULL 现场采集门禁在 ASan 维度上失去验证能力（8 项常驻检查全部超时）；
- 裁定器对「holder island rooted outside the mark roots」一律 keep 的策略在
  大规模 churn 下不收敛（#281 的修复消除了异常路径上的同名现象，list-churn 形态下
  持有对象的边仍然在全堆根枚举之外）。这与 #268 的 slot 级 retain 缺口属于同一区域，
  但表现形态是独立的；
- mem_suite 在慢 ASan 构建下的预算项（deep_return_forest / intern_key_escape）与本族
  签名相同；判据（结束时的 live 上限）还没机会评估，进程就被预算限制杀掉了。

## 根因方向（审计方）

FULL 门禁的 trial-deletion 在判定候选时，对「持有者本身不可达」的岛保守地一律 keep
（#281 修复之前就有的语义）。在这个改动窗口里，每次分配的计数器和现场采集输出（B8-B13）
在大规模 ASan 慢跑下明显拉长每轮耗时（92 轮/600s ≈ 6.5s/轮）。两个因素叠加，就形成
「不收敛 → 持续 keep → 轮数暴涨 → 480s 超时」。可选的修复：① 裁定器允许把持有者不可达的
岛降级判死（#281 单里已记录为方向 2，list-churn 形态也要覆盖）；② 定位持有链时与 #268 的
slot 级 retain 记账合并；③ 校准 Full-Forensics 轮的测试预算与各模式判据（如果保留 keep
始终为真的语义，那么这一轮对已知不收敛的形态应该显式 budget-kill 并记录，而不是空耗到 480s 超时）。

## 复现命令

```bash
# ASan 构建；单测直跑（默认模式全绿——形态仅 full+stress 组合复现）
bash tests/run.sh --only gc --with-suites   # GC Full-Forensics Round 8/72 超时（60m31s）
# mem_suite 同签名面（慢构建预算击杀 + SWEEPKEEP 成片）
bash tests/gc/mem_suite/run.sh              # deep_return_forest / intern_key_escape FAIL_BUDGET（c381833c 实测）
```

## 复现测试用例

- `tests/gc/test_gc_closure_container_churn.al`（本族八项的代表：默认/stress/cycle
  轮通过，full-forensics 轮 480s 超时。修复的验收标准是：这八项在 Full-Forensics 轮
  要么 rc=0，要么给出显式的 budget-kill 判定，另外 mem_suite 的两个预算项复测通过）；
- `tests/gc/mem_suite/src/deep_return_forest.al`（SWEEPKEEP 签名的基准用例）。

## SPEC 引用

SPEC §17 内存治理（FULL 门禁的裁定契约与现场采集轮）；§22（GC 模式语义）。

## 源码证据

- FULL 门禁里裁定 keep 始终为真的路径（gc_full.cc 对被判死的岛在 Ambiguous 时重新裁定的语义，
  #204/#281 系列已有记录）；SWEEPKEEP 输出的就是裁定器 keep 决策的现场记录；
- deep_return_forest 的 stderr：`[SWEEPKEEP] obj=… cls=list rc=1 kept:
  holder island rooted outside the mark roots` ×307.9 万（c381833c 实测摘录）。
