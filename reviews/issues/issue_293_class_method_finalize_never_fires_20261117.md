# Issue #293: [vm/gc] 类方法 `__finalize` 不触发：CallFinalizer 仅走 native-handle 注册路径，SPEC 17.1.2 的 method 形态析构从未执行

- **分类**: 运行时：对象生命周期与 finalizer 解析。属于 SPEC 偏差
- **风险**: **中**。依赖 `__finalize` 释放外部资源（句柄、锁、临时文件）的脚本在
  method 形态下永远不会收到回调。native-handle 形态（`tests/gc/test_gc_weakref.al` 等经
  注册路径的对象）不受影响。无内存安全问题，对象照常回收，缺的只是回调。
- **日期**: 2026-11-17（在全量清理代码内 TODO 标记的那轮中定性）
- **状态**: tofix（2026-12-30 开发方补齐阻塞项，待审计方验收；此前：: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-11-24 延迟派发方案合入，待审计方验收；同批引入的伙伴死引用回归已由 #325 修复）
  2026-11-24 节；守卫翻转为断言并全部通过（SPEC 17.1.2 + gc 聚焦套件 433/433 × 3 轮）

## 2026-11-23 实现试探记录（开发方）

实施方向与已验证事实：

1. 解析工作已有现成基础：实例的 `__finalize` 属性槽同时承载两种形态。
   native-handle 注册存入 `SlotNativeFunc`，类内声明的 `function __finalize`
   存入 `SlotFunction`（DefineFunc 落到 attrs，与 CallFinalizer 现在读取的是同一
   张 attrs 表；FindAttrForCall 在同一张表上覆盖 flatAttrs 闭包形态）。现有实现
   只识别 `SlotNativeFunc`，方法形态被类型分支直接跳过。
2. 调用路径使用 CallSlotFunction（CallFunctionAndReturn 自带嵌套执行环、
   safepoint quorum、nestedNativeDepth_）。类方法按 methodTable 的派发语义
   把 self 作为 vars[0] 传入（IsClassMethodCode 即 parentClassCodeIndex != 0）。
3. 重入时的引用计数问题已有解法：MakeObject 的 retain 相当于接收者借用
   （帧 vars 拷贝经 SlotAssignSlow 再加 1，帧释放减 1，callArgs 释放再减 1 回到
   0）。借用释放落在 rc==1 时需要跳过嵌套级联：用 thread_local FinalizingHeader
   加 GcUnrefImpl 的 prevRc==1 分支头部守卫拦住，做法干净。
4. 残余阻塞（本次回退的根因）：finalizer 体在级联内执行成功
   （order.len=1 验证、ASan release 无 borrow 泄漏），但脚本退出时主帧
   槽仍持有已 FreeObject 的实例，产生 SLABDEAD（Frame dtor ←
   RunCoroSlice 帧栈 teardown）。REFREC 的全环记录显示存在一个持有槽，它的释放
   发生在慢路径记账环之外（fast-path retain 不入环）：销毁级联在 rc==0 时
   启动，而该槽的释放要到 FreeObject 之后才发生。级联内联执行用户代码会
   重排帧释放时序，所以内联方案（级联中直接跑方法）无法完成。
5. 可行方案（待实施）：方法形态的 finalizer 改为延迟派发。销毁级联只
   给对象打标记（对象进入 deferred-finalize 队列、内存保持），在 EndSweep drain
   或 RunCoroSlice 指令边界等安全点再执行方法体并完成释放（deferred-destroy
   管线已有 DeferFree/EndSweep drain 骨架可挂）。native-handle 形态不受
   影响（不构造 ALang 帧），维持在级联内内联执行。
- **状态**: fixed（2026-11-24 开发方按延迟派发方案实现并合入主干）。实现记录见文末
  2026-11-24 节；守卫翻转为断言并全部通过（SPEC 17.1.2 + gc 聚焦套件 433/433 × 3 轮）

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

守卫原本用 strict 断言（当时失败）；现按无在码标记政策转为诊断信号输出
（`signal: method finalize did not fire`）。

## 根因方向

`CallFinalizer` 解析 `__finalize` 时只走 attrs hash 的 native-handle 注册路径；
类方法形态（用户类上定义的 `function __finalize`）不在该解析范围内。修复内容：
method 形态的 finalizer 解析接入类方法查找（与属性方法调用一致），并让
eager destruction 与 sweep 两条死亡路径都能触达。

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
- 守卫历史：该用例以 expected-red TODO 形态在树内多年，2026-11-17 标记政策落地
  时转为工单跟踪。

## 2026-11-24 实现记录（开发方，延迟派发管线合入主干）

方案按 2026-11-23 试探记录的第 5 条实现完成，各项验证全部通过：

1. **级联打标（FinalizeOrDefer）**：三处级联入口（GcUnrefImpl 的 prevRc==1
   非扫路、candidate-pin floor 非扫路、full 模式 toFree 扫描）对 native 形态与
   无 finalizer 形态维持原样的内联执行（native 分支提取为 RunNativeFinalizer，
   语义逐字不变）。method 形态让整个级联停车：队列持有一个按 GcRef 记账的
   retain 单位，对象与属性槽原样保留，调用方跳过 UnrefChildSlots/FreeObject。
   队列单位经普通槽单位把子图的引用计数固定在不低于 1，任何 condemn 环节
   （rc-0 选择、island margin≤0 判定）都触不到它，因此无需 temp-root 或
   dead-set。
2. **安全点排水（DrainPendingFinalizes）**：三个触发点。RunCoroSlice 入口；
   dispatch cadence 门（kCoroSliceTimeCheckInterval 窗口，与 temp-root 排水
   在同一检查点合并）；RequestExplicitCollect 顶部（在请求线程、不持屏障，
   使显式 collect 能确定性地观察到此前已判死对象的 finalizer）。每个条目在
   屏障外以嵌套调用驱动（CallFunctionAndReturn）执行方法体，随后释放队列
   单位，让普通级联完成销毁。kPendingFinalizeFlag（sweepGrace bit 11）同时
   充当去重标记与存活标记：入队置位、FreeObject 清位。排水对已清位的条目
   跳过（即同一次排水内级联中死亡的条目）。完成级联凭仍置位的标志拒绝再次
   入队。
3. **解析路径（VM::ResolveFinalizer）**：查找顺序为动态属性闭包（attrs）、
   类 flat 属性闭包（symbolIndexFlat）、类方法表（methodTableFlat，含链接
   继承）。全程不加锁（将死的对象已被执行方独占，容器锁不可取，因为级联可能
   在持锁方的栈内触发）。模块归属按 methodCode.parentClassCodeIndex 的 owner
   类的 definingModulePtr_（与内联派发同一规则）。每个类惰性缓存
   finalizeMethodIndex_（-1 未解析、-2 无、不小于 0 时为方法
   索引，Code 运行时字段不序列化）。无 finalizer 类型的每次死亡成本保持
   单次 attrs Find，与引入管线之前的 CallFinalizer 相同。
4. **condemn 阶段语义**：island 成员与死亡伙伴在同轮以同一 pin 批量销毁，
   没有延迟窗口（若入队，方法会读到同批已释放的伙伴）。这类对象维持 native
   内联路径，并按 sweep census 计数做诊断。EndSweep 停车的条目先按 sweptSet
   清掉已死伙伴的槽（沿用 t_endSweepDeadSet 的降级清除语义）再入队；full
   模式 toFree 的 method 形态成员从批处理中提取出来（rc-0 成员互不持槽，
   不存在死亡伙伴），pin 统一为队列单位，grace/keep 簿记归零后入队。
5. **收尾排水（Run 尾部）**：MnShutdownWorkers 之后的单线程窗口先排空既有
   队列，再由 QueueLiveMethodFinalizers 把全表存活对象的 method 形态
   finalizer 入队并排空（finalizer 可能再让其他对象死亡）。wholesale release
   随后经 no-op 的 native 分支释放已执行 finalizer 的对象。exit()/panic
   路径（EmergencyReleaseAll）不执行 method 形态（native 形态照旧），这是
   已记录的限制。
6. **SPEC 守卫翻转**：test_finalize.al 的 method 形态信号转 assert（断言
   触发恰好一次），异常吞没的分支保持；验收 = 守卫 rc=0 + gc 聚焦套件
   433/433 × 3 轮（vm_mechanics_rc 活性谷、refbalance 记账平衡、forensics_full
   ambig 收敛三项检查全部通过）。
