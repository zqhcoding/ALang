# tofix_issue_510 — 宽限池复利实测定论 + mem_suite verdict 短尾窗修正（#510）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-26 开发方实测定论与修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_510_windows_full_mode_grace_pool_compound_20261217.md`

## 结论一：立案缺陷形态不再复现（实测定论）

树 6910bf7d1 上，`mem_gc_string_join.al` 直跑（AL_GC_MODE=full AL_GC_STATS=1
AL_SWEEPLIVE_ECHO=40，含与不含 AL_CO_MN=1 各一次）：441 个 GCROUND 全部
`graced=0 kept=0`（立案时 graced=46608/38320/0），live 振荡 7k-36k 后稳态，
slabPages 稳定 330，退出塌缩正常——"宽限池计入 liveCount 的自适应阈值复利"
在当前树不再发生。立案时判负的 rc_intrinsic_churn 与全部检查在 Windows 全量轮
通过。归因候选：同窗口落库的 #552 修正批次（temp-root 登记簿全模式 pin 改变
FULL 模式宽限面；就绪队列 swap-remove 改身份 erase 消除六处清理循环竞争）与
本单候选方向 3 的机制面高度重叠；立案时 SWEEPLIVE-SCAN 定位的"字典被
C++ 侧未追踪面持有"的残迹与就绪队列残留帧形态吻合。归因链以审计方复核为准，
本记录只固定实测行为（发现单解决记录节）。

## 结论二：残余 string_join 红是 verdict 半窗误读（已修）

`tests/gc/mem_suite/src/mem_gc_string_join.al` 设计上是两阶段用例（join 阶段 +
3 倍 concat 阶段），阶段切换的 carve 台阶在实测轨迹中为 42MB 平台 → 40ms 内
台阶 → 130MB 平台稳定——verdict 的 final-20% 尾窗恰好把台阶收进窗内，块均值
漂移超限而误判"continuous growth"。`tests/gc/mem_suite/mem_monitor.al` 两处
rss 判负分支增加 final-8% 短尾窗复检（`TailMeanDrift(ys, 0.92)`）：真实泄漏
在短窗内持续爬升、两窗皆负；收敛爆发短窗平坦、放行——判别契约不变。

## 守卫

mem_suite 既有检查即回归面：string_join 的设计内形态在两窗语义下通过，真实
泄漏形态（rc_intrinsic_churn 立案时的 FAIL_LEAK）在套件内保持可判负。

## 验证（2026-12-26）

- Windows：mem_suite 29/29 全绿（string_join 转绿，其余 28 项无翻转）。
- macOS：mem_suite 30/30 全绿。
- Linux：mem_suite 30/30 全绿。

## 审计方验收记录（2026-12-30）

macOS 上 `bash tests/gc/mem_suite/run.sh` 完整运行：30 项通过、0 项失败，`mem_rc_intrinsic_churn` 与`mem_gc_string_join` 均为 PASS。修复单放宽的尾窗复检在本地运行中没有放行任何泄漏形态。
