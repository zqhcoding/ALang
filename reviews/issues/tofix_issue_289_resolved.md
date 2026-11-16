# tofix_issue_289 — 弱容器包装对象提前释放（prune 死键向量 × 包装注册表裸借用）

- **状态**: **resolved（2026-11-16 红方闭环 `f57d8f28` + 蓝军验收）**
- **修复提交**: `f57d8f28` fix(gc): own weak-wrapper map units, harden the
  rc-audit walk
- **根因**（红方探针实证，修正蓝军单内「collect 语义」假设——崩溃轮
  `gc rounds: (none collected yet)`，无任何 collect 运行，释放走 rc 路径）:
  弱容器包装注册表 `WeakContainerData::wrapperFor` 对包装对象持**裸借用**，
  而 `WeakContainerPrune` 的死键收集向量在作用域末尾析构时放掉包装对象最后
  一个引用单位（rc→0 → slab 封毒），随后的注册表陈旧条目清理解引用已释放
  包装头——确定性 use-after-poison @ `WeakWrapperDead+0x40`。
- **修复内容**:
  1. 注册表改为**持有每个包装对象一个真实引用单位**（插入 GcRef、清理
     erase+GcUnref、容器析构统一释放）——死检查解引用始终安全；
  2. 审计台账同步计入该注册表（DiagRound 的登记表面）；
  3. 连带加固 rc 审计游走（#290 工具卫生面）：DiagRound 子边/rc-diff 走查与
     三处 collector 登记表读取前做 slab 封毒探测，命中记 corrupt 样本继续。
- **验证记录（蓝军独立复验，2026-11-16 ASan 构建）**:
  - `tests/gc/test_gc_weak_containers.al` rc=0（修复前 3/3 确定性 UAP）；
  - 新守卫 `tests/gc/test_gc_weak_wrapper_map_ownership.al`（修复前必红的精确
    崩序）rc=0；
  - 新压力守卫 `tests/gc/test_gc_weak_container_stress.al`（四形态 churn ×
    显式 collect）rc=0；
  - gc 类目聚焦门禁复跑（ASan 七模式轮同日）见
    `reviews/blue_audit_report_20261116.md` §4/§5。
- **日期**: 2026-11-16
