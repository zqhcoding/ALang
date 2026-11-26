# tofix_issue_305 — cycle 模式 safepoint 诊断轮空指针 SIGSEGV（已结案）

- **状态**: resolved（2026-11-23 根因确定，修复已提交进树，双模式复验通过）
- **登记日期**: 2026-11-20
- **关联**: `issue_305_asan_cycle_diaground_null_deref_20261120.md`；修复
  `ef05461c0`；守卫 `tests/gc/test_gc_module_mode_matrix.al`（既有测试即可
  覆盖回归）

## 定案

崩溃不是候选提交造成的字段损坏，而是诊断轮与 explicit 收敛之间的调度交互：

1. explicit 收敛进行中（gcExplicit_=true）时，`gc.retainers/snapshot/diff`
   把当轮的类型改成 kDiag（只改 kind，不清 gcExplicit_）；
2. safepoint 无条件执行 DiagRound：消费 diagTarget_，但不重置 diagOp_；
   其 drain 步骤可能释放对象（收敛收尾读到 progressed=true）；
3. 收敛收尾按陈旧的 kind=kDiag 重拉 barrier，DiagRound 于是以陈旧的
   op=kRetainers、diagTarget_=null 重跑，`target->refcount.load()` 的
   原子加载落在地址 0x0。

ASan 不插桩原子操作，所以只有一次裸 SIGSEGV，没有 sanitizer 报告。release
构建的时序常常恰好避开第 2 步的 progressed 窗口，平台矩阵中「release 存活 /
ASan 确定性崩溃」的分布由此得到解释。回归窗口内的候选提交（配额记账等）与本
崩溃没有因果关系，bisect 免除。

## 修复内容

- runCollection 的 kDiag 分支加 `DiagStaged()` 门控：重拉轮若没有暂存请求
  就直接跳过，零进度轮终止上述类型位移的收敛；
- DiagRound 消费请求时重置 diagOp_；
- kRetainers/kAuditObject 遇到 null target 时上报 `{op, error}`，不再解引用；
- DIAG_TRACE 区段标记（AL_DIAG_TRACE=1）保留，作为该家族缺陷的现场排查工具。

## 复验

- 复现命令：修复前 2/3 rc=139，修复后 20/20 rc=0（cycle/full 双模式，
  含无 trace env 的形态）；
- gc Full-Forensics 套件轮：mode_matrix 连续 4 轮全 PASS；其余 FAIL 是该轮
  已知的预算超时家族，属独立缺陷；
- macOS release 构建冒烟测试通过。

## 遗留

- 平台矩阵的 Linux release 行待实机复验（在 Linux 主机侧重跑同一命令）；
- 该预算超时家族（closure_container_churn 等 480s 超时）是独立的
  开放缺陷，不在本单范围。
