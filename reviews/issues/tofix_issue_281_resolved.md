# tofix_issue_281 — exception_churn 抛出值跨模式滞留（TrThrow 快路径暂存槽泄漏）

- **状态**: **resolved（2026-11-13 修复，2026-11-16 蓝军审计补验收档案）**。rc/full
  双模式末态 live 回落基线带（1302），rcAudit 孤儿 2000/2000 → 0，[SWEEPKEEP]
  0 行；mem_suite 末态 live 上限判据随 C16 基线门落地。
- **修复提交**: `8393ab2b` fix(vm): release the throw-staging local before the
  fast transport jump
- **根因**: TrThrow 快路径 longjmp 直达 dispatch landing pad，跳过抛出帧全部
  C++ 析构——`InstThrow` 的栈顶暂存副本（`auto thrown = CurrentStack().Back()`）
  恰在跳转点存活，每次抛出泄漏 1 个引用单位；被抛 GC 值全部以 rc=1/无可枚举
  持有者孤儿化（rc 记账审计 `gc.rcAudit()` 点名：audited=2001, unaccounted=2000）。
- **修复内容**: `InstThrow`（lang/c/vm/core/ops/control.cc）栈顶值 move 出栈后、
  调用 TrThrow 前显式释放暂存槽（`thrown = Slot()`）；`Exception` 持有自带副本，
  由 TrThrow move-assign 进 transportedException_（根走查覆盖）。全仓 TrThrow
  调用点排查确认仅此一处携带 GC 值的局部量。
- **验证记录**（红方 2026-11-13）:
  | 项 | 修复前 | 修复后 |
  |---|---|---|
  | churn 探针 rcAudit 孤儿 | 2000/2000 | 0 |
  | mem_exception_churn rc 末态 live | ~957,552 | 1302 |
  | mem_exception_churn full 末态 live | ~961,302 | 1302 |
  | full 模式 [SWEEPKEEP]（77 轮不收敛） | 持续 | 0 行 |
- **蓝军复核（2026-11-16）**: mem_suite（rc/full 双模式）聚焦门禁复跑
  mem_exception_churn PASS（末态 live 上限判据在案）；定位工具
  `gc.rcAudit()`（`c47df13c`）与同族 safepoint data-release 批 splice（`888daa4b`）
  代码审读通过；详见 `issue_281_exception_churn_thrown_value_retention_20261111.md`
  的 2026-11-13 节（本档案按协议补建，单内记录保持权威）。
- **日期**: 2026-11-16（补建）
