# tofix_issue_516 — 法证原始区扫描对 TSan 的插桩退出缺失

- **对应缺陷单**: `reviews/issues/issue_516_tsan_mem_suite_sigsegv_20261218.md`
- **状态**: 2026-12-18 开发方修复，待审计方验收

## 根因

`SweepLiveRawScanEmit`（`lang/c/vm/core/gc_roots.cc`）按设计逐字读取每个可读映射区（含模块 .data）
寻找 sweep 受害对象的外部持有者。sweep 在 safepoint 屏障内驱动、worker 停世，但 sysmon 不在屏障内，
扫描期间继续原子翻转自己的全局 bool（`g_dumpRequested.exchange`，SysmonLoop）。扫描的裸 8 字节字读
与原子 1 字节交换落在同一数据段地址，TSan 报告数据竞争并在报告后终止进程——套件的 8 例 FAIL_CRASH
（rc=139）即此，非解释器逻辑崩溃。

定位路径：

1. 套件 env 单跑复现（closure_capture/container_observe/rc_grow_drop 三例）：exit=139、恰好 1 条
   报告、SUMMARY 偏移一致。原票据"单跑不复现"的记录是复现命令漏了套件 env（无 AL_CO_MN=1 则无
   sysmon 并发线程，竞争不触发）。
2. 报告双方帧：主线程 SweepLiveRawScanEmit ← SweepLiveScanIsland ← GcCollector::SweepPhase ←
   Collect ← MNEnterSafepointIfRequested；写方 T1 为 SysMon::SysmonLoop 的原子交换；位置为全局
   合并池 `_MergedGlobals`。
3. 日志结构确认进程结局：workload 跑完输出 done，退出阶段 GC 轮正常，TSan 打印
   "reported 1 warnings" 后 abort，VM 崩溃转储随后输出。

## 修复内容

`SweepLiveRawScanEmit` 的插桩退出由 `no_sanitize("address")` 扩展为
`no_sanitize("address", "thread")`。理由与既有 ASan 退出一致：法证扫描故意读取已释放内存，并且
故意在活线程（屏障外的 sysmon）并发写全局段的同时逐字读取——扫描只做指针形状匹配，不产生写，
脏读无危害，不应参与插桩的同步模型。`SafeReadQword` 走 `vm_read_overwrite` 系统调用，TSan 不
追踪，无需处理；slab 侧扫描（`LANG_GC_NO_SANITIZE`）运行在屏障静默窗口，报告未涉及，不改。

## 验证记录

- 修复前 RED：三例单跑（套件 env + halt_on_error=0）exit=139 + 1 条竞争报告。
- 修复后 TSan 增量重建，8 例 FAIL_CRASH workload 全部 exit=0、零报告、零崩溃转储：
  closure_capture、container_observe、rc_grow_drop、coro_lifecycle、gc_cycle_self、
  mem_gc_intern_key_escape、mem_rc_intrinsic_churn、mem_stress_heavy。
- 弱引用家族七守卫在同 TSan 二进制下零报告（#516 立案会话记录）；mem_suite 的 TSan 验收维度
  随本修复恢复（FAIL_BUDGET 为减速环境项）。
