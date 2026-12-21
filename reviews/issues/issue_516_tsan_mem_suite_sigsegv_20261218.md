# Issue #516: [GC/中] TSan 构建下 mem_suite 批量 FAIL_CRASH——法证原始区扫描与 sysmon 全局标志的数据竞争

- **分类**: 语言运行时（GC 法证扫描与 TSan 构建的兼容性；内存套件验收）。
- **风险**: 中。TSan 是并发缺陷的验收工具，批量崩溃使 GC 维度的 TSan 验收不可用；崩溃本身由一条
  真实数据竞争触发（非调度器逻辑错误）。
- **日期**: 2026-12-18（同日开发方定位并修复，纠正本单最初"无竞争报告、单跑不复现"的定性）
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_516_resolved.md`）。原状态记录：tofix（开发方已修复，待审计方验收；定位与修复记录见
  `reviews/issues/tofix_issue_516.md`）

## 现象（实测）

macOS arm64，`bash build.sh -T`（按 `docs/agents/tsan.md` 的本地门补丁 + Apple clang 21 的 arm64
TSan 运行时）。`bash tests/gc/mem_suite/run.sh`（TSAN_OPTIONS=halt_on_error=0）：30 例中 15 例失败
——FAIL_CRASH 共 8 例（closure_capture、container_observe、coro_lifecycle、gc_cycle_self、
intern_key_escape、rc_grow_drop、rc_intrinsic_churn、stress_heavy），stderr_tail 一律以
`ThreadSanitizer: reported 1 warnings` 收尾；其余为 FAIL_BUDGET（TSan 5-10 倍减速下用例预算不足，
环境性）。崩溃前 sysmon 反复报 "GC safepoint unreached -> preempt broadcast"（TSan 减速下 sweep
拉长的正常抢占广播，与崩溃无因果）。

## 决定性取证（本会话，套件 env 单跑复现）

复现命令必须带齐套件 env——本单最初"单跑不复现"的记录是复现命令漏了
`AL_GC_MODE=full AL_CO_MN=1 ...`：没有 `AL_CO_MN=1` 就没有 sysmon 并发线程，竞争不复现。

```
env AL_GC_MODE=full AL_CO_MN=1 AL_CO_MAXPROCS=1 AL_GC_STATS=1 AL_GC_THRESHOLD=5000 \
  TSAN_OPTIONS=halt_on_error=0 \
  output/bin/al tests/gc/mem_suite/src/mem_closure_capture.al
```

closure_capture、container_observe、rc_grow_drop 三例单跑全部 exit=139、恰好 1 条竞争报告、
SUMMARY 偏移完全相同（al:arm64+0x100399fa0）：

```
WARNING: ThreadSanitizer: data race
  Read of size 8 at 0x00010454e590 by main thread:
    #0 SweepLiveRawScanEmit<...> (al:arm64+0x100399fa0)
    #1 SweepLiveRawScan  #2 SweepLiveScanIsland  #3 GcCollector::SweepPhase()
    #4 GcCollector::Collect()  #5 MNEnterSafepointIfRequested()::$_2
    #6 MNEnterSafepointIfRequested()  #7 RunCoroUntilDone  #9 VM::Run
  Previous atomic write of size 1 at 0x00010454e590 by thread T1:
    #0 std::__cxx_atomic_exchange<bool>
    #2 lang::vm::SysMon::SysmonLoop()
  Location is global '_MergedGlobals' at 0x00010454e590 (al+0x1022da590)
```

进程结局：workload 本体跑完（输出 `done`），退出阶段 GC 轮正常，随后 TSan 打印
`reported 1 warnings` 并终止进程（abort），VM 崩溃转储输出 `[CRASH] TERMINATE`。套件记录的
FAIL_CRASH rc=139 即 TSan runtime 报告竞争后的进程终止，不是解释器逻辑崩溃。

## 根因

全模式 sweep 的法证反查扫描 `SweepLiveRawScanEmit`（`lang/c/vm/core/gc_roots.cc`）按设计逐字读取
每个可读映射区（线程栈、模块 .data、malloc 堆）寻找受害对象的外部持有者；主线程在 safepoint 屏障
内驱动 sweep，worker 全部停世，但 **sysmon 不在 safepoint 屏障内**——它在扫描期间继续翻转自己的
全局原子 bool（`g_dumpRequested.exchange`，`lang/c/vm/sysmon.cc` SysmonLoop）。扫描的裸 8 字节
字读取与该原子 1 字节交换落在同一数据段地址（链接器合并全局池 `_MergedGlobals`），TSan 将
非原子读与原子写的并发判定为数据竞争并终止进程。

竞争本身无危害（扫描只做指针形状匹配，读到的脏值不产生任何写），但它是真实的跨线程未同步读，
且 TSan runtime 报告即终止，使整组 full 模式 workload 全部记 FAIL_CRASH。该函数已因"故意读取
释放/毒化内存"对 ASan 选择退出插桩，TSan 侧漏掉了同理由的退出。

## 修复（开发方，2026-12-18）

`SweepLiveRawScanEmit` 的插桩退出从 `no_sanitize("address")` 扩展为
`no_sanitize("address", "thread")`（`lang/c/vm/core/gc_roots.cc`），与既有 ASan 退出同一设计理由：
法证扫描故意并发读取活线程内存与已释放内存，不参与插桩的同步模型。`SafeReadQword` 走
`vm_read_overwrite` 系统调用读取，TSan 不追踪，无需处理；slab 侧扫描运行在屏障静默窗口，本次
报告未涉及，不动。

## 验证记录（开发方）

- 修复前 RED：三例单跑（套件 env）exit=139 + 1 条上述报告（closure_capture、container_observe、
  rc_grow_drop），SUMMARY 偏移一致，单报告类别。
- 修复后 TSan 增量重建，8 例 FAIL_CRASH workload 全部按套件 env + halt_on_error=0 复跑：
  exit=0、零 `WARNING: ThreadSanitizer`、零崩溃转储——closure_capture、container_observe、
  rc_grow_drop、coro_lifecycle、gc_cycle_self、mem_gc_intern_key_escape、mem_rc_intrinsic_churn、
  mem_stress_heavy。
- 修复不触碰解释器逻辑（单属性扩展），Release 树行为无变化路径。

## 影响

- TSan 构建下 GC 维度的内存套件验收被恢复（FAIL_BUDGET 例外：TSan 减速下预算需放宽，见
  `docs/agents/tsan.md`）。
- mem_suite 监控 Harness 不采集子进程 stderr 的缺口仍在（本次靠单跑复现补齐现场）；崩溃现场
  采集改进另行跟进。
