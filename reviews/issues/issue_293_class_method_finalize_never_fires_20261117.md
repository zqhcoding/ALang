# Issue #293 — [vm/gc] 类方法 `__finalize` 不触发：CallFinalizer 仅走 native-handle 注册路径，SPEC 17.1.2 的 method 形态析构从未执行

- **分类**: 运行时（对象生命周期 × finalizer 解析）——SPEC 偏差
- **风险**: **中**——依赖 `__finalize` 释放外部资源（句柄/锁/临时文件）的脚本在
  method 形态下永不回调；native-handle 形态（`tests/gc/test_gc_weakref.al` 等经
  注册路径的对象）不受影响。无内存安全问题（对象照常回收），纯回调缺失。
- **日期**: 2026-11-17（TODO 痕迹全量清扫轮定性）
- **状态**: **fixed（2026-11-24 红方按延迟派发方案实现落树）**——实现记录见文末 2026-11-24 节；守卫翻转
  为断言并全绿（SPEC 17.1.2 + gc 聚焦套件 433/433 × 3 轮）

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
- **状态**: **fixed（2026-11-24 红方按延迟派发方案实现落树）**——实现记录见文末 2026-11-24 节；守卫翻转
  为断言并全绿（SPEC 17.1.2 + gc 聚焦套件 433/433 × 3 轮）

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

## 2026-11-24 实现记录（红方，延迟派发管线落树）

方案按 2026-11-23 试探的第 5 条落地，全部面绿：

1. **级联打标（FinalizeOrDefer）**：三处级联入口（GcUnrefImpl 的 prevRc==1
   非扫路、candidate-pin floor 非扫路、full 模式 toFree 扫描）把 native 形态
   与无 finalizer 形态维持内联原样（native 腿提取为 RunNativeFinalizer，
   语义逐字不变），method 形态整段级联停车——队列持有一个 GcRef 记账的
   retain 单位，对象与属性槽原样保留，调用方跳过 UnrefChildSlots/FreeObject。
   队列单位经普通槽单位把子图钉在 rc≥1，任何 condemn 面（rc-0 选择、
   island margin≤0 判定）都够不到它，无需 temp-root 或 dead-set。
2. **安全点排水（DrainPendingFinalizes）**：三个触发点——RunCoroSlice 入口、
   dispatch cadence 门（kCoroSliceTimeCheckInterval 窗口，跟 temp-root 排水
   同点折叠）、RequestExplicitCollect 顶部（请求线程、无屏障持有，显式
   collect 确定性观测到此前弃亡对象的 finalizer）。每条目在屏障外以嵌套
   调用驱动（CallFunctionAndReturn）执行方法体，随后丢掉队列单位让普通
   级联完成销毁；kPendingFinalizeFlag（sweepGrace bit 11）是去重票与
   活性票：入队置位、FreeObject 清位，排水对清位条目跳过（同排水内
   级联弃亡的条目），完成级联凭仍置位标志拒绝再入队。
3. **解析面（VM::ResolveFinalizer）**：动态属性闭包（attrs）→ 类 flat 属性
   闭包（symbolIndexFlat）→ 类方法表（methodTableFlat，含链接继承），锁自由
   （弃亡对象独占，容器锁不可取——级联可在持锁方栈内触发）。模块归属按
   methodCode.parentClassCodeIndex 的 owner 类 definingModulePtr_（与内联
   派发同规）。每类惰性缓存 finalizeMethodIndex_（-1 未解析/-2 无/≥0 方法
   索引，Code 运行时字段不序列化），无 finalizer 类型的每次死亡成本保持
   单次 attrs Find——预管线的 CallFinalizer 成本。
4. **condemn 面语义**：island 成员与死亡伙伴同轮同 pin 批量销毁，无延迟
   窗口（入队方法会读到同批释放的伙伴），维持 native 内联并按 sweep
   census 令牌计数诊断；EndSweep 停车条目先按 sweptSet 清掉已死伙伴槽
   （t_endSweepDeadSet 的降级清除语义）再入队；full 模式 toFree 的 method
   形态成员从批处理中提取（rc-0 成员互不持槽，无死亡伙伴面），pin 归一
   为队列单位 + grace/keep 簿记归零后入队。
5. **收尾排水（Run 尾）**：MnShutdownWorkers 之后的单线程窗口先排空既有
   队列，再 QueueLiveMethodFinalizers 全表入队存活对象的 method 形态
   finalizer 并排空（finalizer 可再弃亡更多），wholesale release 随后经
   no-op native 腿释放已 final 化对象。exit()/panic 路径（EmergencyReleaseAll）
   不跑 method 形态（native 形态照旧），为已记录限制。
6. **SPEC 守卫翻转**：test_finalize.al 的 method 形态信号转 assert（断言
   触发恰一次），异常吞没腿保持；验收 = 守卫 rc=0 + gc 聚焦套件
   433/433 × 3 轮（vm_mechanics_rc 活性谷、refbalance 记账平衡、forensics_full
   ambig 收敛三面全绿）。
