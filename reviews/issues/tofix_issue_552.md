# tofix_issue_552 — ASan 模式轮三面：临时根 FULL 无 pin、readyQueue_ 按陈旧索引移除、stress 吞吐（#552）

- **状态**: tofix（2026-12-25 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_552_asan_mode_gc_root_poison_family_20261223.md`

## 根因

1. **MarkPush 读毒化家族（full 轮 5 例）**：`AddTempRoot/RemoveTempRoot` 在 FULL 模式
   不加引用单元（注释称"registry is a mark-root snapshot and marked=true already
   covers newborns"）。marked=true 只保护 sweep 判定；RC 急释路径
   （`GcUnrefImpl` prevRc==1 即 FinalizeOrDefer→UnrefChildSlots→FreeObject）不读
   mark。list.map/filter 在守卫存活期内执行尾部 `GcUnref(snapList)`：出生 pin 已被
   first-ref 机制释放、守卫无 pin，rc 0 → 立即释放 → 登记簿悬空 → 下一轮
   GcMarkRoots 的 tempRoots 遍历读死头。rc/cycle 模式因 pin 免疫（这正是 pin 在
   cycle 模式先修过一次的同类问题——"barrier prune treating its birth-pin-only
   newborn as abandoned"）。
2. **MN=0 wedge 容器溢出**：`RunCoroUntilDone` 的退出排空循环在
   `RunCoroSlice(other)` 之后按切片前的索引执行 `readyQueue_[ri] = back();
   pop_back()`；切片里的嵌套驱动（观察者 `h.result`）弹出条目，索引越过收缩后的
   size。ASan 报 container-overflow WRITE；release 形态是静默丢 pop（完成帧留在
   队列、队尾条目被覆盖，帧泄漏靠 ~VM 整批回收掩盖）。同语句还有第二个险面：
   FinishCoro 的等待者唤醒把帧 push 到队尾，swap-assign 会覆盖新入队条目。
3. **GC-stress closure_churn 超时**：非活锁——ASan+stress 下完成需 272 秒（实测，
   无 mark-verify）；工作负载对轮数平方复杂度（FireDue 每轮全表扫描 _timers），
   3000 轮下 ASan+stress 无法落入 240 秒预算。

## 修复内容

- `gc_collector.h`：临时根在所有模式 pin——AddTempRoot 一律 `GcRef(h)`，
  RemoveTempRoot 先摘登记条目再 `GcUnrefNoCandidate(h)`；注释更新（FULL 的
  "marked 覆盖 newborns" 论断不覆盖 RC 急释路径）。
- `core/coro/drive.cc`：六处 readyQueue_ 清理循环的 swap-remove 统一改为按身份
  erase（文件局部 `EraseReadyQueueEntry`；嵌套清理已摘除的帧 find 不到即跳过）。
  替换元素落回 ri 的扫描语义与 swap-remove 一致。
- `tests/gc/test_gc_closure_container_churn.al`：`AL_CO_SCHED_STRESS=on` 下轮数
  3000→800（先例：test_co_safepoint_wait_point_survives 的按轮型收缩；覆盖是
  threshold 压力下的闭包-容器形态，非固定轮数）。
- `tests/gc/test_gc_refbalance_churn.al`：父用例的计数过滤器排除
  `[REFBALANCE-NOTE]` 行——打印器契约明确 delta≤3 的正残差是长命对象 teardown
  记账（notes，非 findings），原过滤器会把它计成失衡。

## 守卫

即用例本身：refbalance（full 轮跑即守卫，修复前 3/3 中止）、wedge（MN=0 直跑，
修复前 5/5 中止）、closure_churn（GC-stress 轮，修复前超时）。

## 验证记录（2026-12-25，macOS）

- ASan 构建：`bash tests/run.sh --only gc --fresh` 六轮 91/91 全绿（含 full-forensics
  与 GC-stress 轮）；wedge 直跑 5/5 干净；closure_churn 完整 GC-stress 环境
  （stress+MN=2+threshold=64+AL_MARK_VERIFY=1）19 秒完成。
- Release 构建：`--only gc,coroutine --fresh` 七轮全绿（285×3、194、91×3）。
- 取证过程证据（临时探针，已随修复撤除）：AL_ROOT_TRACE 崩溃轮首个临时根即死头
  （type=0/List）；AL_TEMPROOT_FREEWATCH 抓到 FreeObject 现场
  （HandleListMethod→GcUnref，登记仍含该头）。
