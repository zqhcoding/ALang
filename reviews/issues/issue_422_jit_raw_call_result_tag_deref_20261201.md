# Issue #422: [jit·高] 编译调用路径的裸 slot 结果带 kTagObject 标签流入对象指针消费点：解引用 0xFFF1 前缀垃圾地址

- **分类**: JIT（trace 编译器 arm64 × slot 编码契约）
- **风险**: 高（字段实测确定性 SIGSEGV；当前树的 recorder 形状门槛挡住了大部分触发形状，但契约缺口在）
- **日期**: 2026-12-01
- **状态**: resolved（2026-12-01，对象指针操作数在装载点统一剥 tag；守卫 tests/jit/test_jit_method_object_return_tag.al）

## 现象（字段证据）

另一开发树上的 JIT 探针（纯 ALang 热循环）确定性 SIGSEGV：18 次运行崩溃签名一致，fault addr 形如
`0xfff10001_047afdd8` / `0xfff10001_01e8fdd8` / `0xfff10001_04cdfdd8` / `0xfff10001_0294fdd8`。
高 32 位 `0xFFF1_0001` 即 `ptr | kTagObject`（`kTagObject = 0xFFF1 << 48`，lang/c/vm/slot.h）——
带标签的 slot 值被当裸 Object* 解引用。崩点 PC 落在 JIT 代码缓冲（回溯帧无符号，地址紧邻堆对象），
背靠 `RunCoroUntilDone`（assist 驱动路径，vm frame 快照为空与之相符）。

## 根因

编译调用路径（`CompileCallMethodRuntime`）把 fallback 调用结果以 IR_VOID（裸 slot 位）装进结果寄存器。
树内声明的契约是"IR_PTR 生产者交给消费者的一律是剥掉 NaN-box 标签的指针"
（`CompileNewObject` 的注释、`CompileLoadGlobal`/`CompileNewObject` 的 mask 都是按此实现），
但对象指针消费点把寄存器值直接当裸指针交给运行时 helper：

- 方法接收者（`JitCallMethodRuntime` 的 `reinterpret_cast<Object*>(objPtr)`）；
- 属性读写对象（`JitLoadAttrInt/Float`、`JitStoreAttrInt/Float` 的 objPtr）；
- 内联下标降低的实体寄存器（发射态 `ldr [reg, #listDataOff]`，崩点无符号与字段一致）。

raw 结果（IR_VOID，标签仍在）一旦到达这些点，解引用地址带上 0xFFF1 前缀即崩溃。

## 修复

新增 `EmitLoadObjectArgFromRegOrSpill`：装载后按 `Slot::kPtrMask` 剥标签，替换方法接收者、
LoadAttr（int/float 两分支）、StoreAttr（int/float 两分支）五处的对象操作数装载。裸堆指针过 mask
不变，带标签的 slot 值被还原为裸指针。IR_VOID 结果寄存器保持裸位不变（store 路径按契约原样写 var）。

## 可达性说明（审计留档）

当前树的 recorder 形状门槛使多数 raw-result 消费形状无法成 trace（下标实体要求 IR_PTR、
属性 store 的值要求 IR_INT/FLOAT、若干调用形状在录制期 Abort）。本次无法在当前树蒸馏出红态复现；
修复按契约缺口处理（消费点自证健全改为生产/消费两端共同保证），字段签名（fault addr 的 0xFFF1
前缀 + 无符号 JIT 帧）与该家族吻合。守卫覆盖链式调用、属性读/写、下标实体、var 往返各形状，
当前在解释路径与可 trace 路径上全部绿。

## 复现与守卫

`output/bin/al tests/jit/test_jit_method_object_return_tag.al`——对象返回值方法（不可内联体）的
五类消费形状断言，`--only jit` 三轮 71×3 全绿（含本守卫）。
