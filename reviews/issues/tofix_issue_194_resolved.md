# tofix_issue_194 — Slot 拷贝赋值「先释放后保留」UAF 处置档案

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

## 状态

tofix（等待蓝军验收）
