# tofix_issue_281: exception_churn 抛出的值在两种模式下都不被回收（TrThrow 快路径暂存槽泄漏）

- **状态**: resolved（2026-11-13 修复，2026-11-16 审计方审计补建验收档案）。rc 与 full
  两种模式下，结束时的 live 对象数都回落到基线区间（1302）；rcAudit 报告的孤儿对象由
  2000/2000 变为 0；[SWEEPKEEP] 输出 0 行。mem_suite 结束时的 live 上限判据随 C16
  基线门一并实现。
- **修复提交**: `8393ab2b` fix(vm): release the throw-staging local before the
  fast transport jump
- **根因**: TrThrow 的快路径用 longjmp 直接跳到 dispatch landing pad，跳过抛出帧里
  全部 C++ 析构。`InstThrow` 放在栈顶的暂存副本（`auto thrown = CurrentStack().Back()`）
  正好在跳转点还活着，因此每次抛出都泄漏 1 个引用单位。被抛出的 GC 值全部变成
  rc=1、又没有可枚举持有者的孤儿对象。rc 记账审计 `gc.rcAudit()` 给出的数字是
  audited=2001, unaccounted=2000。
- **修复内容**: `InstThrow`（lang/c/vm/core/ops/control.cc）把栈顶值 move 出栈之后、
  调用 TrThrow 之前，显式释放暂存槽（`thrown = Slot()`）。`Exception` 自己持有副本，
  由 TrThrow 用 move-assign 放进 transportedException_，根遍历因此能覆盖它。
  排查全仓库的 TrThrow 调用点之后确认，只有这一处局部变量携带 GC 值。
- **验证记录**（开发方 2026-11-13）:
  | 项 | 修复前 | 修复后 |
  |---|---|---|
  | churn（反复创建并丢弃对象）探针的 rcAudit 孤儿 | 2000/2000 | 0 |
  | mem_exception_churn rc 末态 live | ~957,552 | 1302 |
  | mem_exception_churn full 末态 live | ~961,302 | 1302 |
  | full 模式 [SWEEPKEEP]（77 轮不收敛） | 持续 | 0 行 |
- **审计方复核（2026-11-16）**: mem_suite 在 rc 与 full 两种模式下的聚焦验证复跑中，
  mem_exception_churn 通过，结束时的 live 上限判据有记录。定位工具
  `gc.rcAudit()`（`c47df13c`）以及同族的 safepoint data-release 批 splice（`888daa4b`）
  代码审读通过。详见 `issue_281_exception_churn_thrown_value_retention_20261111.md`
  的 2026-11-13 一节。本档案是按流程补建的，单据内的记录仍然是权威来源。
- **日期**: 2026-11-16（补建）
