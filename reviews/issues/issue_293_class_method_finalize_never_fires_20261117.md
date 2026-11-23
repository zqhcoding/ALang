# Issue #293 — [vm/gc] 类方法 `__finalize` 不触发：CallFinalizer 仅走 native-handle 注册路径，SPEC 17.1.2 的 method 形态析构从未执行

- **分类**: 运行时（对象生命周期 × finalizer 解析）——SPEC 偏差
- **风险**: **中**——依赖 `__finalize` 释放外部资源（句柄/锁/临时文件）的脚本在
  method 形态下永不回调；native-handle 形态（`tests/gc/test_gc_weakref.al` 等经
  注册路径的对象）不受影响。无内存安全问题（对象照常回收），纯回调缺失。
- **日期**: 2026-11-17（TODO 痕迹全量清扫轮定性）
- **状态**: open（2026-11-23 红方实现试探一轮，定位到级联重入的结构性前置，转延迟派发方案待实施）

## 2026-11-23 实现试探记录（红方）

实施方向与已验证事实：

1. **解析面是现成的**：实例的 `__finalize` 属性槽同时承载两种形态——
   native-handle 注册存 `SlotNativeFunc`，类内声明的 `function __finalize`
   存 `SlotFunction`（DefineFunc 落 attrs，与 CallFinalizer 现读的同一
   attrs 表；FindAttrForCall 同表覆盖 flatAttrs 闭包形态）。现实现只认
   `SlotNativeFunc`，方法形态被类型分支直接跳过。
2. **调用面走 CallSlotFunction**（CallFunctionAndReturn 自带嵌套执行环、
   safepoint quorum、nestedNativeDepth_），类方法按 methodTable 派发语义
   传 self 为 vars[0]（IsClassMethodCode 即 parentClassCodeIndex != 0）。
3. **重入计账已解**：MakeObject 的 retain 即接收者借用（帧 vars 拷贝经
   SlotAssignSlow 再 +1，帧释放 -1，callArgs 释放 -1 回 0）；借用释放落在
   rc==1 时需跳过嵌套级联——thread_local FinalizingHeader + GcUnrefImpl
   的 prevRc==1 分支头部守卫，形态干净。
4. **残余阻塞（本次回退的根因）**：finalizer 体在级联内执行成功
   （order.len=1 验证、ASan release 无 borrow 泄漏），但脚本退出时主帧
   槽仍持有已 FreeObject 的实例 → SLABDEAD（Frame dtor ←
   RunCoroSlice 帧栈 teardown）。REFREC 全环显示存在一个其释放在慢路径
   记账环之外的持有槽（fast-path retain 不入环），销毁级联在 rc==0 时
   启动，而该槽的释放在 FreeObject 之后才发生——级联内联执行用户代码会
   重排帧释放时序。内联方案（级联中直接跑方法）不可闭环。
5. **可行方案（待实施）**：方法形态 finalizer 改延迟派发——销毁级联只
   打标（对象进 deferred-finalize 队列、内存保持），EndSweep drain /
   RunCoroSlice 指令边界等安全点再执行方法体并完成释放（deferred-destroy
   管线已有 DeferFree/EndSweep drain 骨架可挂）。native-handle 形态不受
   影响（不构造 ALang 帧），维持级联内联。
- **状态**: open（2026-11-23 红方实现试探一轮，定位到级联重入的结构性前置，转延迟派发方案待实施）

## 观测行为（实测，macOS arm64 ASan 构建）

`tests/SPEC/17_memory_governance/2_lifecycle_finalize/test_finalize.al`（SPEC
17.1.2 镜像）中 method 形态守卫：

```al
class Res {
  function __finalize() {
    order.append("finalized")
  }
}
r = Res()
r = 0
# order == [] —— finalizer 从未执行
```

守卫原 strict 断言红；现按无在码标记政策转为诊断信号输出
（`signal: method finalize did not fire`）。

## 根因方向

`CallFinalizer` 解析 `__finalize` 仅走 attrs hash 的 native-handle 注册路径；
类方法形态（用户类上定义的 `function __finalize`）不在该解析面内。修复面：
method 形态的 finalizer 解析接入类方法查找（与属性方法调用一致），并在
eager destruction 与 sweep 两条死亡路径都触达。

## 复现命令

```bash
output/bin/al tests/SPEC/17_memory_governance/2_lifecycle_finalize/test_finalize.al
# 现状 rc=0 但打印 "signal: method finalize did not fire"；
# 修复验收 = 打印 "signal: method finalize fired" 且守卫其余断言保持绿。
```

## SPEC 引用

SPEC §17.1.2（lifecycle and finalizers：`__finalize` 在 eager destruction
执行一次；finalizer 异常不外逃）。

## 源码证据

- `tests/SPEC/17_memory_governance/2_lifecycle_finalize/test_finalize.al`
  （SPEC 镜像守卫，原 TODO 标记已按无在码标记政策转为信号输出）；
- 守卫历史：该面以 expected-red TODO 形态在树多年，2026-11-17 标记政策落地
  时转正为工单跟踪。
