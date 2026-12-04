# tofix_issue_143: #135 有界 refill 后共享 freelist 大量驻留：每轮清空、超量 carve、再缓慢回到平台（macOS ASan mem_suite FAIL_LEAK 伪影）

- **处置定性**: 判据修正（信号错位），分配器实现保持原样。
- **数据刷新（HEAD 复测）**: release 构建 slabPages 平台约 157 页（b128=79，
  f≈40k 深驻留，守恒成立：页×槽 = f + cache + live），mem_suite release
  **29/29 全部通过**。单据原「9→35 / f=7478」数据早于 #136 等 GC 提交，机制已变。
  候选调节项在 ASan 单跑实测中都不能消除该伪影，已全部撤销：深度自适应批量
  （min(depth,512)，把滞后的供给信号当成了需求，线程囤积被放大，页 157→149 但 f 翻倍）、
  carve 溢出限量（+896kB→+704kB）、cache 高水位 256/128→64/32（+640kB）。
- **真根因**: ASan 泄漏判定用 `ReservedBytes`（= PageCount×64KB）。对 churn
  （反复创建并丢弃对象）工作负载它是**单调页棘轮**（slab 页永不归还 OS；carve
  平台跟随每轮瞬态需求形状，如后段异常 payload 变大），与泄漏无关。
  ALLOC_TRACE 轨迹证实：live 为
  跨 sweep 锯齿（相位噪声）、reserved 阶梯爬升。
- **修复**（`e0fa885a`，`lang/c/vm/gc.{h,cc}` + `tests/gc/mem_suite/mem_monitor.al`）:
  ① `ALLOC_TRACE` 行增发第三列 live 对象数（新增
  `GcCollector::LiveObjectCount()`，registerMutex_ 保护的 all-objects 走查）。
  ② 监控 ASan 判定改为比较**相邻两个尾四分位的 live 最小值**（post-sweep
  下限）。真泄漏会抬高下限，逐个锯齿点的比较不可用；reserved 数字保留在消息中作
  上下文；无 live 列的旧轨迹回落原 reserved 判定（floor > 8 对象 FAIL）。
- **验证**（ASan 构建）: exception_churn 下限 27→21、rc_intrinsic_churn
  515→57、bigstring_container_churn 4481→4225——三者全部 FAIL_LEAK → PASS；
  真泄漏探针（全局 list 无限增长）**+48 万对象正确 FAIL_LEAK**（判据有效性）。
- **状态**: resolved（2026-10-09，兼任红蓝，全量门禁见 README.md 7.7）
