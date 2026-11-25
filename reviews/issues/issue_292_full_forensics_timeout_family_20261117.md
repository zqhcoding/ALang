# Issue #292 — [gc/门禁] GC Full-Forensics 轮 8 项测试 480s 超时挂死（full+stress 组合收敛面）：SWEEPKEEP 「holder island rooted outside the mark roots」成片不收敛，#281 签名在大规模 churn 形态重现

- **分类**: 运行时（FULL 门裁定收敛 × 大规模 churn 形态 × 门禁能力）
- **风险**: **中**——GC Full-Forensics 门禁轮 8/72 项全为 ~480s 超时（轮耗时 60m31s，
  绝大部分为超时等待）；该轮是 FULL 取证门的常驻验证面，当前在 ASan 构建上实际
  不可用。其余五轮（主轮/单 worker/强制并行/GC stress/GC cycle）同批全绿——
  形态高度模式特异（full-forensics 独有）。生产 rc/cycle 路径不受本轮影响，
  但 FULL 模式的收敛正确性在 ASan 维度失去验证能力；mem_suite 慢构建侧的
  同签名预算失败（见下）提示非纯轮内噪声。
- **日期**: 2026-11-17（蓝军 2026-11-16 审计轮门禁发现，fix `f57d8f28` 前后双测量）
- **状态**: **resolved（2026-11-25 收口）**——扫描成本修复 `f94f91ce2` 后 gc
  类目六模式轮 72/72 全绿（Full-Forensics 轮 60m31s/8 项超时 → 6m43s 零
  超时，ASan 构建实测）。根因主面为取证扫描的每轮重置预算：不收敛 keep
  形态下数百轮重扫同一岛（全堆游走 + stderr 洪水）吞掉轮预算——扫描预算
  改进程生命周期后轮次按自然耗时完成。**剩余开放面全部闭合（2026-11-25）**：
  mem_suite 慢构建预算面同口径复测 **29/29 全绿**（deep_return_forest /
  intern_key_escape 均 PASS，live 包络有界），且全程 **SWEEPKEEP 零行**——
  「holder island rooted outside the mark roots」成片不收敛面在 mem_suite
  形态亦消失（与 #268 收网轮结论一致：持有面已被当前根枚举 + 账本全面
  覆盖）。方向②（持有链记账汇合）由 #268 收网轮实质完成（rcAudit 全账本
  + ACCT 点名面落地）；方向①（降级判死语义）对现存形态失去作用对象
  （无不收敛岛），keep 恒真语义维持原设计并文档化于本单。

## 观测行为（实测，macOS arm64 ASan 构建）

1. **fix `f57d8f28` 前（HEAD c381833c）全量七模式轮**：GC Full-Forensics 轮
   73 项中 7 项 480s 超时（60m48s）；mem_suite `deep_return_forest`
   FAIL_BUDGET（602s / 84 轮 / 峰值 RSS 10.5GB）+ stderr 成片
   `[SWEEPKEEP] cls=list rc=1 kept: holder island rooted outside the mark roots`
   **307.9 万对象**（#281 修复后的同签名面在 list-churn 形态以更大规模重现）；
   `intern_key_escape` FAIL_BUDGET（600s / 92 轮 / 峰值 11.2GB）。两者在
   2026-11-11 ASan 门禁（mem_suite 18/19）均 PASS → 窗口回归。
2. **fix `f57d8f28` 后（蓝军聚焦复验 `--only gc` 六模式轮）**：主轮/单 worker/
   强制并行/GC stress/GC cycle 五轮 71-72/72 全绿（#289 修复面全部转绿），
   **Full-Forensics 轮 64/72——同族 8 项全部仍超时**：
   `test_gc_coro_cancel_frame_churn / test_gc_closure_container_churn /
   test_gc_module_mode_matrix / test_gc_slab_cache_walk_select_cancel /
   test_gc_mn_channel_forin_park / test_gc_list_method_receiver_park_churn /
   test_gc_mn_send_park_forin / test_gc_coro_rethrow_queue_ref`
   ——全部「仅 Full-Forensics 轮红、其余轮绿」的跨轮不一致形态
   （runner Final Summary 一致性节逐项在案）。`test_gc_module_rc_audit`
   在前三轮红为 #290 残余的 committed expected-red（严格账本断言，单内已注记），
   与本族无关。

## 影响

- FULL 取证门的 ASan 维度验证能力丧失（8 项常驻看护全部超时）；
- 裁定器对「holder island rooted outside the mark roots」的 keep 恒真策略在
  大规模 churn 下不收敛（#281 修复消除了异常路径的同签名面，list-churn 形态
  的持有面仍在全堆根面之外）——与 #268 slot 级 retain 缺口同域但形态独立；
- mem_suite 的 slow-ASan 预算面（deep_return_forest / intern_key_escape）与
  本族同签名，判据（末态 live 上限）在预算击杀前无机会评估。

## 根因方向（蓝军）

FULL 门 trial-deletion 的 candidate 判定对「持有者本身不可达」的岛保守 keep
恒真（#281 修复前的既有语义），窗口内 per-allocation 计数器/取证面（B8-B13）
在大规模 ASan 慢跑下显著放大轮耗时（92 轮/600s ≈ 6.5s/轮），两因素叠加使
「不收敛 → keep 持续 → 轮数爆炸 → 480s 超时」。修复面：① 裁定器对不可达
持有者岛允许降级判死（#281 单内已记录的方向 2，list-churn 形态需同覆盖）；
② 持有链定位与 #268 slot 级 retain 记账汇合；③ Full-Forensics 轮测试预算
与模式判据校准（若保留 keep 恒真语义，则该轮对已知不收敛形态应显式
budget-kill 并记录，而非 480s 假挂）。

## 复现命令

```bash
# ASan 构建；单测直跑（默认模式全绿——形态仅 full+stress 组合复现）
bash tests/run.sh --only gc --with-suites   # GC Full-Forensics Round 8/72 超时（60m31s）
# mem_suite 同签名面（慢构建预算击杀 + SWEEPKEEP 成片）
bash tests/gc/mem_suite/run.sh              # deep_return_forest / intern_key_escape FAIL_BUDGET（c381833c 实测）
```

## 复现测试用例

- `tests/gc/test_gc_closure_container_churn.al`（八项族代表：默认/stress/cycle
  轮绿，full-forensics 轮 480s 超时——修复验收 = 八项族在 Full-Forensics 轮
  全部 rc=0 或显式 budget-kill 判定 + mem_suite 双预算面复测）；
- `tests/gc/mem_suite/src/deep_return_forest.al`（SWEEPKEEP 签名锚点）。

## SPEC 引用

SPEC §17 内存治理（FULL 门裁定契约与取证轮）；§22（GC 模式语义）。

## 源码证据

- FULL 门裁定 keep 恒真路径（gc_full.cc 判死岛 Ambiguous 重裁语义，
  #204/#281 系列在案）；SWEEPKEEP 输出即裁定器 keep 决策的取证面；
- deep_return_forest stderr：`[SWEEPKEEP] obj=… cls=list rc=1 kept:
  holder island rooted outside the mark roots` ×307.9 万（c381833c 实测摘录）。
