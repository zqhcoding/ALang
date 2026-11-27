# 194: [VM/GC/高] Slot 拷贝赋值「先释放后保留」：LoadAttr 用属性值覆写临时接收者槽位时读后释放（UAF），容器属性读出无效值且可崩溃

## Category
VM（值语义 Slot 拷贝赋值的执行顺序 × 属性读取对栈顶槽位的覆写 × GC 引用计数）

## Risk
高。静默数据损坏，并伴随依赖顺序的 flaky（间歇性、不一定复现）错误或崩溃：从临时实例上
读取堆对象值属性（list/dict/set/bytes 等非 storeless 槽）返回悬垂槽位，表现为 `AttributeError: object
has no attribute 'len'`、`type()` 报 `object`，并偶发触发带 watchdog 转储的进程崩溃。
标量（bool/int/interned string）因 storeless 位型侥幸存活，掩盖了破坏范围。此前没有测试
覆盖「临时对象 × 容器属性」形态，缺陷首次暴露于 initializer-inheritance matrix 守卫。

## Date
2026-10-19

## Status
resolved（2026-11-07 审计方验收通过：守卫 test_class_inherit_matrix.al 转绿；SlotRetainSlow 先保留后释放
的顺序已复核全部赋值站点，无回归）


## Observed behavior (measured)
最小复现形态（同一模块内即可出现，与跨模块无关）：

```alang
class L2 {
    vl = [1, 2]
    b = false
    s = "hi"
}
<: %"type = {type(L2().vl)}\n"    # 实测输出: object（应为 list）
<: %"{L2().vl.len}\n"             # 实测: AttributeError / 偶发崩溃转储
<: %"{L2().b}\n"                  # 实测: false（storeless 侥幸正确）
```

`AL_LOG_MODULES=vm:debug` 的跟踪输出（决定性证据）：

```
[class_ops.cc InstNewObject] Executing class L2 initialization instructions, vars: 3
[class_ops.cc RunClassInit] RunClassInit completed for L2
[attr.cc InstLoadAttr] offset: 116, attrName: vl
[attr.cc InstLoadAttr] Loaded attr (flat): vl = 6.7695117327357871e-312   # 释放后读出的指针位型
[attr.cc InstLoadAttr] Loaded attr (flat): b = 2.1317254057202457e+130    # 释放后读出的垃圾
```

同一属性赋给具名变量后一切正常（`x = L2(); x.vl` → list）：局部变量让接收者继续存活，
掩盖了释放顺序的差异。只有当接收者是临时值（栈顶唯一引用）时才必现。

## Root cause (confirmed)
`InstLoadAttr`（attr.cc）的所有命中路径都以「属性值覆写栈顶接收者槽位」收尾：

- flat 快路径 `CurrentStack().Back() = obj->flatAttrs[flatIdx]`
- 运行时内联缓存路径 `CurrentStack().Back() = obj->flatAttrs[flatIdx]`
- 符号扫描路径 `Slot &flatVal = obj->flatAttrs[fi]; ... CurrentStack().Back() = flatVal;`
- attrs 哈希回退路径 `CurrentStack().Back() = *attrSlot`（指向接收者的 attrs 存储）

`Slot::operator=`（storeless 之外的慢路径）走 `SlotAssignSlow`，原实现的顺序是
先 `SlotDestroySlow()` 释放旧值、再 `SlotCopySlow()` 保留新值。当新值的位型恰好
取自旧值的资源图内部（旧值 = 临时实例对象，新值 = 其 flatAttrs/attrs 里的容器槽）时：

1. 赋值参数 `newData` 的位型在调用点捕获（此时仍有效）；
2. `SlotDestroySlow` 释放接收者 → 引用计数归零 → 对象销毁 → flatAttrs 向量销毁 →
   其中的 list 槽 `GcUnref` → 容器对象被释放；
3. `data_ = newData` 写入悬垂位型，`SlotCopySlow` 对已释放内存 `GcRef`（堆破坏）；
4. 后续 `.len`/`type()` 读到悬垂槽 → 无效的类型标签（float 位型/`object`）→ 错误或崩溃。

storeless 位型（inline int、double、interned string、裸指针）不需要引用操作，位型在
释放前已捕获，所以侥幸正确；这正是 `b`/`s` 正常而 `vl` 损坏的原因。

## Resolution
`lang/c/vm/slot.h`：

- 新增 `SlotRetainSlow(uint64_t data)`（把原 `SlotCopySlow` 的净荷保留逻辑参数化），
  `SlotCopySlow` 委托它；
- `SlotAssignSlow` 改为先保留新值、再释放旧值：同样的两次引用操作，只是交换成安全
  顺序，不存在新值无主的窗口；引用计数净变化不变（+1/-1），无泄漏。

该修复覆盖所有「新值别名旧值资源图」的拷贝赋值点（LoadAttr 的四条路径、StoreAttr、
子脚本读取等），移动赋值不受影响（已核查全部调用点均来自独立局部槽）。JIT 复用同一个
`Slot`（trace_recorder.h 仅前向声明），一并修复。

## 复现命令

```bash
output/bin/al tests/class/cross_module_import/test_class_inherit_matrix.al
# 期望（SPEC §7.2）：exit 0，全部矩阵断言通过
# 修复前实测：exit 1，line 48 AttributeError / 偶发崩溃转储
```

## 复现用例

- `tests/class/cross_module_import/test_class_inherit_matrix.al`（既有守卫，line 46-51
  为直读触发形态；随修复转绿）
- 最小形态（同模块临时对象 + 容器属性，见 Observed behavior）不需要新用例，matrix 的
  `DList().vl.len` 直读断言已经是最小覆盖。
