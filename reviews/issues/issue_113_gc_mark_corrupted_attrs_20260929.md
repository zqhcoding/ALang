# Issue #113: [GC/高·既有] 取消停泊中的协程、所在帧消亡、共享实例闭包三者叠加导致堆损坏，GC 标记阶段段错误

（2026-09-30 由 #108 改号：原编号与 fault-escape 单项用例文件 `issue_108_single_stress_fault_escape` 冲突）

- **分类**: VM 运行时（GC / SlabAllocator / 协程取消路径）
- **风险**: **高**（进程 SIGSEGV 崩溃且没有任何诊断信息；"读循环协程超时取消"是事件驱动应用的标准模式）
- **日期**: 2026-09-29
- **状态**: resolved（2026-09-30 开发方修复 `3dc4f44b` + `59036c70`，审计方验收通过，见 `tofix_issue_113_resolved.md`；
  同批 `3ef57319` 将 mem_suite 的判定改为对照分配器工件，关闭了 macOS RSS 噪声的咨询项）

## 复现

```bash
cd <checkout>
AL_GC_THRESHOLD=1 AL_CO_SCHED_STRESS=on timeout 60 output/bin/al tests/gc/test_gc_coro_cancel_frame_churn.al
# 一组 8 次：2/8 exit 139（SIGSEGV），崩溃发生在启动后 1 秒内（压力调度下
# 0.4-0.7s，即前 ~100 个迭代内）；其余运行打印 dispatched=N / PASS 正常完成。
# 去掉 stress、拉长 churn（2 万迭代）：每次运行 ~20-25% 崩溃率。
```

## 崩溃签名（两个崩溃点，属于同一类堆损坏）

Site A — GC 标记阶段踩坏的对象：

```
3   al  lang::vm::GcCollector::DrainMarkStack + 108
5   al  lang::vm::VM::MnEnterSafepointIfRequested + 444
6   al  lang::vm::VM::RunCoroUntilDone
```

崩溃点在 `MarkProcessOne` 的 `GcType_Object` 分支遍历 `o->attrs`（FlatHashMap）的位置。
对象头还在 mark 栈上，其 attrs 指向的内存已经被改写。

Site B — 分配路径踩坏 freelist：

```
3   al  lang::vm::SlabAllocator::Alloc + 228
4   al  lang::vm::GcNew<Object> + 48
5   al  lang::vm::VM::IntrinsicChannelSelect(...)::$_0::operator()
```

abort forensics（崩溃中止时的现场记录）事件环显示，崩溃前最后 48 条事件是主循环
channelSelect 超时定时器的正常 dispatch（tag=3，ctx 为堆帧指针）与 cancel（tag=2）交替出现，
调度活动没有异常迹象。损坏发生在堆侧：已被清扫并复用的对象或空闲链，被 GC 或分配路径
第二次解引用。

## 触发形态（只用 stdlib，详见复现测试文件头注释）

1. 函数帧内 spawn 协程，闭包捕获共享实例（实例本体 + 其上的 channel）；
2. 协程停泊在 channelSelect 等待（原生 readRaw 停泊版本同样触发），300ms 后
   cancel + join，随后函数帧消亡；
3. 三个并发 method 协程（快速 select 轮询 / 信号等待 / 定时器 + 总线投递）持续运行；
4. 主循环高频 churn（反复创建并丢弃对象）带 dict attrs 的实例和字符串、排空总线、写 stdout；
5. `AL_GC_THRESHOLD=1` 放大触发窗口。

排除项：关闭 JIT 仍然崩溃；不需要 lexer、tap 或探针协议；不需要额外调度压力（stress
只提高命中概率并把崩溃时点提前）。共性是**协程在停泊中被取消、所在帧消亡、闭包捕获共享实例**。

## 候选根因（供排查）

- `GcCollector::TraceSlot` 的注释（gc.cc:464-472）已记录同类隐患：闭包不受 GC 管理，
  捕获帧返回后 upvalue 关闭并离开 openUpvalues 链，捕获的 Object 若没有其他根引用就会被
  清扫，闭包内留下悬空引用，造成 double-free（同一内存被释放两次）和 slab freelist 损坏。现有路径把"从 slot 可达的
  闭包"放入 markCallableStack_ 延迟处理，但有两点未覆盖：取消 + join 后残留的协程保存帧是否
  仍可达；其 upvalue 从 open 翻转到 closed 的时序是否与清扫交错。
- 崩溃形态的核心是"在协程停泊时取消它"：取消与收尾路径（保存栈、结果槽、upvalue 闭包
  的释放顺序）与 GC safepoint（Site A 的 `MnEnterSafepointIfRequested` 帧）的交错时序，
  值得优先排查。

## 复现测试

`tests/gc/test_gc_coro_cancel_frame_churn.al`（环境变量由 `.al.env` 固定为
`AL_GC_THRESHOLD=1` + `AL_CO_SCHED_STRESS=on`；在 gc 类目 90s 预算内运行）。

## 审计方验收（2026-09-30，macOS arm64 release，c25c3d10）

- 复现协议连续运行 8 次（环境变量固定为 `AL_GC_THRESHOLD=1` + `AL_CO_SCHED_STRESS=on`）：**8/8 干净完成**，
  修复前为 2/8 出现 SIGSEGV。全量套件运行 3 轮（含 gc 类目与 mem_suite 92-95s），全部通过。
- 修复内容核对：`59036c70` 把 stats 采样移到 Collect 末尾，消除 SweepPhase 无锁 unlink 的竞态窗口；
  ReleaseAll 先清子槽再释放，对齐 SweepPhase 的次序，消除析构时 ~Slot GcUnref 的悬挂引用。
  `3dc4f44b` 让线程缓存达到高水位时把内存回吐给共享 freelist，消除 M:N 模式下主线程 GC 扫掠的囤积。
  这种囤积会使 RSS 随跨线程交接不断累积增长；`AL_SLAB_VERIFY` 诊断钉外来缓存指针。
- 附带关闭：macOS mem_suite 的 RSS 噪声咨询项（`3ef57319` 将判定改为对照分配器工件）。
