# tofix_issue_305 — cycle 模式 safepoint 诊断轮空指针 SIGSEGV（已闭环）

- **状态**: resolved（2026-11-23 根因定锤 + 修复落树 + 双模式复验）
- **登记日期**: 2026-11-20
- **关联**: `issue_305_asan_cycle_diaground_null_deref_20261120.md`；修复
  `ef05461c0`；守卫 `tests/gc/test_gc_module_mode_matrix.al`（既有测试即
  回归面）

## 定案

崩溃非候选提交的字段损坏，而是**诊断轮 × explicit 收敛的调度交互**：

1. explicit 收敛进行中（gcExplicit_=true），`gc.retainers/snapshot/diff`
   把轮类位移为 kDiag（只改 kind，不清 gcExplicit_）；
2. safepoint 无条件执行 DiagRound——消费 diagTarget_ 但不重置 diagOp_；
   其 drain 步骤可能 free（收敛收尾读到 progressed=true）；
3. 收敛收尾按陈旧 kind=kDiag 重拉 barrier → DiagRound 以陈旧
   op=kRetainers + diagTarget_=null 重跑 → `target->refcount.load()`
   原子加载落 0x0。

ASan 不插桩原子操作（裸 SIGSEGV 无 sanitizer 报告）；release 构建的
时序常避开第 2 步的 progressed 窗口——平台矩阵「release 存活 / ASan
确定性」由此解释。回归窗口内候选提交（配额记账等）与本崩溃无因果，
bisect 免除。

## 修复内容

- runCollection 的 kDiag 分支加 `DiagStaged()` 门控（重拉轮无暂存请求
  则跳过，零进度轮终止位移收敛）；
- DiagRound 消费请求时重置 diagOp_；
- kRetainers/kAuditObject 对 null target 上报 `{op, error}` 不复引用；
- DIAG_TRACE 区段标记（AL_DIAG_TRACE=1）留作该家族的取证工具。

## 复验

- 复现命令：修复前 2/3 rc=139 → 修复后 20/20 rc=0（cycle/full 双模式、
  含无 trace env 形态）；
- gc Full-Forensics 套件轮：mode_matrix 已完成 4 轮全 PASS（其余 FAIL
  为该轮已知预算超时家族，独立缺陷）；
- macOS release 构建烟测通过。

## 遗留

- 平台矩阵 Linux release 行待实机复验（Linux 主机 侧重跑同命令）；
- 该轮预算超时家族（closure_container_churn 等 480s 超时）为独立
  开放缺陷，不在本单范围。
