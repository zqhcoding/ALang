# tofix_issue_289 — 弱容器包装对象被提前释放（prune 死键向量 × 包装注册表裸借用）

- **状态**: resolved。2026-11-16 红方完成修复 `f57d8f28`，蓝军验收通过。
- **修复提交**: `f57d8f28` fix(gc): own weak-wrapper map units, harden the
  rc-audit walk
- **根因**（红方探针实测；修正蓝军单内的「collect 语义」假设——崩溃轮
  `gc rounds: (none collected yet)`，没有任何 collect 运行，释放走 rc 路径）：
  弱容器包装注册表 `WeakContainerData::wrapperFor` 对包装对象只持裸借用。
  `WeakContainerPrune` 的死键收集向量在作用域末尾析构时，放掉包装对象的最后
  一个引用单位（rc→0，slab 随即毒化），随后的注册表陈旧条目清理就会解引用
  已释放的包装头，形成确定性 use-after-poison，报在 `WeakWrapperDead+0x40`。
- **修复内容**:
  1. 注册表改为持有每个包装对象一个真实引用单位：插入时 GcRef，清理时
     erase+GcUnref，容器析构时统一释放。死亡检查中的解引用因此始终安全。
  2. rc 审计的登记记录同步计入该注册表（DiagRound 的登记内容）。
  3. 连带加固 rc 审计遍历（#290 的工具本身缺陷）：DiagRound 子边/rc-diff 走查与
     三处 collector 登记表读取前先做 slab 毒化探测，命中则记为 corrupt
     样本并继续。
- **验证记录（蓝军独立复验，2026-11-16 ASan 构建）**:
  - `tests/gc/test_gc_weak_containers.al` rc=0（修复前 3/3 确定性 UAP）；
  - 新守卫 `tests/gc/test_gc_weak_wrapper_map_ownership.al`（修复前必红的精确
    崩溃时序）rc=0；
  - 新压力守卫 `tests/gc/test_gc_weak_container_stress.al`（四种形态 churn ×
    显式 collect）rc=0；
  - gc 类目聚焦门禁复跑（ASan 七模式轮，同日）见
    `reviews/blue_audit_report_20261116.md` §4/§5。
- **日期**: 2026-11-16
