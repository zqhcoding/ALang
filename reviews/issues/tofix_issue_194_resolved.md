# tofix_issue_194: Slot 拷贝赋值「先释放后保留」导致 UAF 的处置档案

> 同一天有两份 `issue_194_*` 文件，对应两个独立缺陷（值语义的赋值顺序问题、GC 策略与
> watchdog 的交互问题）。按 #185 的先例合并成一张 tofix 档案，分节记录。

## A. Slot 拷贝赋值「先释放后保留」UAF（issue_194_slot_copy_assign_loadattr_uaf）

### 根因（定案，见 issue 单）
`Slot::operator=` 的慢路径原来的顺序是：先 `SlotDestroySlow()` 释放旧值，再
`SlotCopySlow()` 保留新值。当新值的位型取自旧值对象内部（临时实例对象 →
其 flatAttrs/attrs 里的容器槽）时，保留动作会在已经释放的内存上执行 GcRef，破坏堆；
后续 `.len`/`type()` 读到悬垂槽，报错或崩溃。storeless 位型（inline
int/double/interned string/裸指针）不需要引用操作，所以恰好正确。这就是 `b`/`s` 正常而
`vl` 损坏的原因。

### 修复（`d2d1db6c`，`lang/c/vm/slot.h`）
- 新增 `SlotRetainSlow(uint64_t)`：把原 `SlotCopySlow` 中保留新值引用的逻辑参数化，
  `SlotCopySlow` 改为委托它；
- `SlotAssignSlow` 改为先保留新值、再释放旧值：引用操作次数不变（+1/-1），顺序安全，
  最终引用计数不变，也没有泄漏。这覆盖了 LoadAttr 的四条路径、StoreAttr、下标读取等
  所有「新值别名旧值对象内部」的拷贝赋值点。移动赋值的调用点逐一核查过，都是独立的局部槽。

### 验证
- 守卫 `tests/class/cross_module_import/test_class_inherit_matrix.al` rc=0
  （修复前是 line 48 AttributeError，或者偶发崩溃转储）。
- 本次会话的全量门禁主轮中，class 类别 53/53 通过。

## 状态

tofix（等待审计方验收）
