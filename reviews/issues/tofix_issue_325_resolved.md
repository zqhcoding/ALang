# tofix_issue_325: full 模式 method-finalize 伙伴死引用

- **状态**: resolved（2026-12-07 审计方验收：守卫 test_gc_finalize_partner_island.al 直跑 PASS（三模式），mem_suite 全绿）
- **根因**（`lang/c/vm/gc_full.cc` 原提取块）: method-form finalize 成员在 pin pass
  之前从 `toFree` 提取。伙伴对象即使 rc 仍为正，也会被同一轮的 sweep verdict 判死并在
  `FreeObject` 释放，而提取成员的属性槽仍指向它；drain 执行方法体时读取已释放对象。
  EndSweep 路径在入队前用 dead set 清死伙伴槽（`DeferSweepFinalize`），full 模式提取
  路径没有等价处理。
- **修复**:
  1. 提取移到 pin pass 之后（`gc_full.cc`）。提取成员先带 sweep pin 清死伙伴槽，再
     归一 refcount 入队。
  2. 新增 `GcCollector::ClearDeadPartnerSlots`（`gc_destroy.cc`），复用 EndSweep 的
     attrs/flatAttrs 遍历与 dead 降级清槽；`DeferSweepFinalize` 与 full 提取共用。
  3. 已入队对象（`kPendingFinalizeFlag`）在 pin 前从 `toFree` 摘出并保持 rc 不变：
     队列拥有该对象，full 轮不得再释放它。
  4. 归一入队清 `kDestroyDeferredFlag` / `kBirthPinFlag` / `kCandidateFlag`：
     - 前者避免 `store(0)+GcRef` 触发死引用探针；
     - 中者在 cycle 模式丢弃了 birth pin 的单位后必须同步清标志，否则 prune 会再释放一次；
     - 后者让 cycle 的候选缓冲中陈旧条目按 flag 检查退役，不再按过期 rc 快照回收队列对象。
  5. 队列与在途 drain 条目加入 mark-root 快照（`SnapshotPendingFinalizeRoots`，
     `gc_root_walk.h`）。queue 的 GcRef 单位只挡 rc 路径，挡不住 mark-sweep。
  6. drain 改为 `inflightFinalizes_` 在途集合 + 重入保护；每条 finalizer 执行期间保持
     mark root，完成后先摘 root 再做完成 unref。方法体执行期间用 `GcGuard` 延迟回收轮次。
  7. `pendingFinalizes_` 增 generation 配对（与 `deferredFrees_` 同款）；drain 先 ASan
     影子探针再读代际、flag。
  8. `RunMethodFinalizer` 在 `frameDepth_ == 0` 时安装临时 base frame（slice 入口的
     drain 早于协程栈换入），调用结束后清空临时栈。否则 `CallFunctionAndReturn` 在
     depth 0 上按 `frameStack_[-1]` 重锚，ASan 实测 heap-buffer-overflow。
- **守卫**: `tests/gc/test_gc_finalize_partner_island.al`（原 RED，三模式转绿）；
  `tests/SPEC/17_memory_governance/2_lifecycle_finalize/test_finalize.al` 维持
  “finalizer 恰好一次”契约。
- **验证**:
  - release：守卫默认 / `AL_GC_MODE=cycle` / `AL_GC_MODE=full` 各 3–5 次 rc=0；
    cycle 模式修复前 5/5 SIGBUS。
  - release `bash tests/run.sh --fresh --only gc`：六轮 73/73 全绿。
  - ASan（独立 ASan 工作树，增量构建）：守卫默认 / cycle / full 三模式 rc=0，
    SPEC 17 finalize rc=0；同目录复跑 `test_gc_cycle_micro_shapes`、
    `test_gc_attr_cycle_reclaim`、`test_gc_coro_alloc`、`test_gc_mixed_cycle_string`、
    `test_gc_deep_return` 全 rc=0。
  - `AL_MEM_DEBUG=1 AL_GC_MODE=cycle` 直跑零 `SLABDEAD` / dead-object 记录。
  - Windows 构建主机（x64/MSVC）：守卫默认模式 PASS。
- **验收门槛**: 守卫全模式转绿；gc 聚焦套件全绿；#293 的延迟派发契约不变。
