# tofix_issue_115: 单 worker+stress 下 mn_chaos 计数冻结

- **原定性**: worker 提前异常死亡 + 共享 dict RMW 丢更新（2026-10-01 升级
  为"单线程语义正确性损坏"）。
- **定论（2026-10-02 深挖）**: **运行时行为正确，缺陷在测试不变量的统计
  健全性**。现场排查采用临时诊断副本逐层排除：
  1. 失败轮 0.012s 结束（720 次迭代不可能含 sleep）→ worker 非挂起；
  2. catch 处 `e.toString().contains("chaos drill")` 全部 `hit=true` →
     排除异常通道损坏（worker 未提前死亡）；
  3. 冻结快照跨轮完全一致（{a:15,b:20,c:40}）→ 确定性收敛，非竞态抖动；
  4. 机制：共享 RMW PRNG（seedRef）在单 worker+stress 切片边界上合法丢
     更新 → 全部 worker 收敛到同一种子 → 抽取同一 op → op 混合塌缩为
     纯自旋（op=5 且 i%17≠0 时为无操作迭代）→ `c >= 100`（churn 下限，
     即反复创建并丢弃对象的次数下限）失效。非同步 RMW 丢更新是测试自注的 advisory 语义，运行时无违约。
- **修复**: `test_co_mn_chaos.al` Worker 的 op 抽取改为**每 worker 独立
  LCG**（prng = SEED*1000+id），混合比例不再依赖共享状态的竞态结局；
  seedRef 保留为共享容器竞态负载（每迭代写入、不用于抽 op）。死代码
  Nxt 移除。测试内注释记录收敛机制与依据。
- **验证**: 单 worker+stress 探针 2/5 → **0/5**（守卫 8 连跑全过，计数
  分布健康 c≈1360-1440）；默认并行模式 ×3 全过；迭代总量与 faults 计数
  与修复前 PASS 轮一致（faults=3）。
- **状态**: tofix（待审计方验收）
- **审计方验收（2026-10-02）**: resolved。反转论证严格复核通过——单 worker 单线程
  ≠ 跨协程指令级顺序，stress 微切片可在 RMW 序列中间切换（与 Go 单线程多
  goroutine RMW 竞态同构），测试自注 advisory 语义在案，原「顺序语义损坏」定性
  作废；排查链条（快速失败轮/异常通道完好/确定性冻结快照）自洽。独立验证：
  `probe_chaos_single_stress.al` × 3 轮全 0/5；守卫 4 模式矩阵全绿；全量双轮
  1066/1066 ×2。
