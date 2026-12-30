# 552 — [VM GC/中] ASan 构建在多模式轮暴露的 GC 根毒化读与退出容器溢出家族

- **分类**: VM GC（ASan 敏感度暴露的既有缺陷家族；非本轮改动引入）
- **风险**: 中（ASan 构建必现中止；Release 构建不受影响，Release 套件全绿）
- **日期**: 2026-12-23
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-25 开发方修复完成，待审计方验收；三面根因与修复记录见
  `reviews/issues/tofix_issue_552.md`）

## 现象（全部实测，2026-12-22，macOS arm64 ASan 构建）

ASan 构建（`bash build.sh -A`）在套件模式轮下稳定暴露以下失败，改动前基线（stash 重建）
逐项复现，与 #445 修复无关：

1. `AL_GC_MODE=full`（Full-Forensics 轮）5 项中止：MarkPush 读毒化对象（use-after-poison，
   READ 1 at GcMarkRoots → ForEachRootSlot → MarkRootSink::Header → TraceObject → MarkPush）。
   GC 根槽引用了已被释放并毒化的对象，即 full 模式的根登记簿持有了死对象：
   - test_gc_refbalance_churn（3/3 复现）
   - test_gc_coro_rethrow_queue_ref（3/3 中止）
   - test_gc_mn_channel_forin_park（1/3 中止）
   - test_gc_list_method_receiver_park_churn（轮内偶发）
   - test_gc_slab_trap_churn（轮内复现）
2. `AL_CO_MN=0`（Single-Worker 轮）：test_co_shutdown_result_wedge 中止（readyQueue_ 容器
   溢出写，RunCoroUntilDone 内 swap-remove 写越当前 size 标注区；5/5 复现）。
3. `AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_GC_THRESHOLD=64`（GC Stress 轮）：
   test_gc_closure_container_churn 超时/失败（基线超时 3/3）。

Release 构建（`bash build.sh`）coroutine+gc 七轮 1522/1522 全绿；macOS 全量套件（2026-12-22，
7 轮 5751/5751）全绿。缺陷只在 ASan 的毒化/容器标注敏感度下表现，Release 为静默或无影响。

## 影响面

ASan 构建的套件轮无法作为验收门（模式轮红）；full 模式的根登记簿缺陷若同样存在于
Release，形态是标记阶段读已释放内存（静默破坏），需要排除。

## 根因方向

1. full 模式根毒化（MarkPush 家族）：根槽的登记与清除不对称——某个 root-slot 持有者
   （退出的协程帧、模块命名空间、native 持有表）在对象释放后没有从根集合移除。排查顺序：
   `AL_REFNODE_TRACE` 抓中毒化对象的首轮回收轨迹；对 GcMarkRoots 的根来源逐类核对
   （execs/frames、module namespace、native-held 表、exit handlers、注册表）在 full 模式
   释放路径上的清理时序；与 rcAudit 的持有者画像交叉。
2. wedge 容器溢出：退出排空与 ~VM 阶段 readyQueue_ 的 clear/pop 顺序竞争——某次 swap-remove
   或 push 发生在 clear 之后的标注区。需要在退出序列上加断言（clear 后 push 即 abort）定位
   调用方。
3. closure_churn 超时：stress + AL_GC_THRESHOLD=64 下的进度问题（基线即超时），先确认是
   活锁还是吞吐退化。

## 复现命令

```
cd <checkout>
bash build.sh -A
export AL_GC_MODE=full; output/bin/al tests/gc/test_gc_refbalance_churn.al   # 中止
AL_CO_MN=0 output/bin/al tests/coroutine/test_co_shutdown_result_wedge.al                          # 中止
```

## 根因与修复（2026-12-25，三面各自定位）

1. **MarkPush 读毒化家族（5 例，full 轮）**：FULL 模式的临时根登记是"无 pin 的 mark 根
   快照"——marked=true 只覆盖 sweep，而 RC 急释路径（减到 0 即析构+释放）不读 mark。
   list.map/filter 的快照列表在守卫存续期内被处理尾部的 `GcUnref(snapList)` 减到 0
   （出生 pin 已被 first-ref 机制释放、FULL 模式守卫无 pin），对象在登记存活时死亡，
   下一轮 mark 从登记簿读死头即 use-after-poison。取证链：临时根来源打点（崩溃轮首个
   临时根即死头）→ `AL_TEMPROOT_FREEWATCH` 在 FreeObject 抓到释放现场
   （HandleListMethod→GcUnref，type=1 List）。修复=临时根在所有模式 pin（登记即
   GcRef、移除即 GcUnrefNoCandidate，先摘条目再释放）。
2. **MN=0 wedge 容器溢出**：退出排空循环对 `RunCoroSlice(other)` 之后的 DONE 帧
   按**切片前的索引**做 `readyQueue_[ri] = back()` swap-remove，而切片内嵌套驱动
   （观察者的 h.result）会弹出条目使索引越过收缩后的 size（ASan container-overflow；
   release 是静默丢 pop——完成帧留在队列、队尾条目被覆盖）。且 FinishCoro 的等待者
   唤醒会把帧追加到队尾，swap-assign 会覆盖新入队条目。修复=drive.cc 六处清理循环
   统一改按身份 erase（嵌套清理已摘除的帧找不到即跳过）。
3. **GC-stress closure_churn 超时**：吞吐问题非活锁——ASan+stress 下用例完成但
   272 秒（工作负载对轮数是平方复杂度：_timers 全表扫描每轮）。stress 下收缩轮数
   （3000→800，先例为 test_co_safepoint_wait_point_survives 的按轮型收缩），完整
   套件环境实测 19 秒。

## 验证

- 修复前复现：refbalance_churn 3/3 中止、wedge 5/5 中止、closure_churn 3/3 超时。
- 修复后（macOS ASan 构建）：`--only gc --fresh` 六轮 91/91 全绿（含 full-forensics
  与 GC-stress 轮）；wedge 直跑 5/5 干净；closure_churn 完整套件环境 19 秒。
- release 构建 `--only gc,coroutine --fresh` 七轮全绿（285×3、194、91×3），身份
  erase 与 pin 无 release 回归。
