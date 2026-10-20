# tofix_issue_194 — 两份同号单合并档案：Slot 拷贝赋值 UAF + burst 分配堆棘轮

> 同日两份 `issue_194_*` 文件为两独立缺陷（值语义赋值顺序 / GC 策略×watchdog 交互），
> 按 #185 先例合并一张 tofix 档案，分节记录。

## A. Slot 拷贝赋值「先释放后保留」UAF（issue_194_slot_copy_assign_loadattr_uaf）

### 根因（定案，见 issue 单）
`Slot::operator=` 慢路径原顺序为先 `SlotDestroySlow()` 释放旧值、再
`SlotCopySlow()` 保留新值。当新值位型取自旧值资源图内部（临时实例对象 →
其 flatAttrs/attrs 里的容器槽）时，保留动作对已释放内存做 GcRef（堆破坏），
后续 `.len`/`type()` 读悬垂槽报错或崩溃。storeless 位型（inline
int/double/interned string/裸指针）无需引用操作故侥幸正确——`b`/`s` 正常而
`vl` 损坏的分层原因。

### 修复（`d2d1db6c`，`lang/c/vm/slot.h`）
- 新增 `SlotRetainSlow(uint64_t)`（原 `SlotCopySlow` 净荷保留逻辑参数化），
  `SlotCopySlow` 委托之；
- `SlotAssignSlow` 改为先保留新值、再释放旧值：同样两次引用操作、安全顺序，
  净引用计数不变（+1/-1），无泄漏。覆盖 LoadAttr 四路径、StoreAttr、下标读等
  全部「新值别名旧值资源图」拷贝赋值点；移动赋值调用点逐一核查均为独立局部槽。

### 验证
- 守卫 `tests/class/cross_module_import/test_class_inherit_matrix.al` rc=0
  （修复前 line 48 AttributeError / 偶发崩溃转储）。
- 本会话全量门禁主轮 class 类别 53/53 绿。

## B. burst 分配堆棘轮 × watchdog 误杀（issue_194_burst_alloc_heap_ratchet_watchdog）

### 根因（定案，见 issue 单）
1. 自适应 GC 阈值按 `liveCount × growthFactor_(2.0)` 棘轮，持续 burst 下每轮
   容忍 ~6.8M 垃圾 → 堆棘轮至多 GB（57MB 文件 → 6.2GB RSS）。
2. sweep 由 quorum 内最后到达的执行器在 safepoint 屏障内运行，其余执行器停车
   ——心跳停摆是设计使然；sysmon 无 GC 感知 ⇒ 慢 sweep 被当作卡死，升级抢占
   4 轮后 DumpAndAbort。
3. 附带：nudge 探针在 collect in-flight 期间按 gcPendingFlag_ 误记账；
   `static_cast<int>(liveCount * growthFactor_)` 大 growthFactor 下 int 溢出。

### 修复（本会话红方落树，未单列提交——随批次合入）
- `AdjustThreshold()`：自适应阈值钳制在 `AL_GC_MAX_THRESHOLD`（默认 4M 对象；
  `AL_GC_THRESHOLD` 固定模式不受影响）；先钳后转 int（顺带修溢出）。
- sysmon 心跳 collect 感知：collect in-flight 期间以 collector 进度计数器
  （mark drain / sweep walk / free loop 每 1024 对象一 tick）替代心跳判据；
  计数器冻结 120s 才判 wedge abort。nudge 探针 collect 期不记账。

### 验证
- 守卫 `tests/gc/test_gc_burst_threshold_cap.al`：rc=0
  （`PASS burst threshold cap: passes=3 rows=240000`，ratchet pin env + 精确计数）。
- 本会话 `--only gc --fresh` 聚焦回归全绿。

## 状态

tofix（等待蓝军验收）
