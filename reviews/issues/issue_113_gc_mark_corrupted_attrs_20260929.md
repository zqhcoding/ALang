# Issue #113 — [GC/高·既有] 取消停泊协程 + 所在帧消亡 + 共享实例闭包 → 堆损坏，GC 标记段错误

（2026-09-30 由 #108 改号：原编号与 fault-escape 单 `issue_108_single_stress_fault_escape` 冲突）

- **分类**: VM 运行时（GC / SlabAllocator / 协程取消路径）
- **风险**: **高**（进程 SIGSEGV 无诊断；"读循环协程超时取消"是事件驱动应用的标准模式）
- **日期**: 2026-09-29
- **状态**: resolved（2026-09-30 红方修复 `3dc4f44b` + `59036c70`，蓝军验收通过，见 `tofix_issue_113_resolved.md`；
  同批 `3ef57319` 将 mem_suite 判定改为对照分配器工件，收敛 macOS RSS 噪声咨询项）

## 复现

```bash
cd ~/repo/alang
AL_GC_THRESHOLD=1 AL_CO_SCHED_STRESS=on timeout 60 output/bin/al tests/gc/test_gc_coro_cancel_frame_churn.al
# 一组 8 次：2/8 exit 139（SIGSEGV），崩溃发生在启动后 1 秒内（压力调度下
# 0.4-0.7s，即前 ~100 个迭代内）；其余运行打印 dispatched=N / PASS 正常完成。
# 去掉 stress、拉长 churn（2 万迭代）：每次运行 ~20-25% 崩溃率。
```

## 崩溃签名（两个罹难点，同一损坏类）

Site A — GC 标记阶段踩坏的对象：

```
3   al  lang::vm::GcCollector::DrainMarkStack + 108
5   al  lang::vm::VM::MnEnterSafepointIfRequested + 444
6   al  lang::vm::VM::RunCoroUntilDone
```

崩溃点即 `MarkProcessOne` 的 `GcType_Object` 分支遍历 `o->attrs`（FlatHashMap）——
对象头还在 mark 栈上，其 attrs 内存已被改写。

Site B — 分配路径踩坏的 freelist：

```
3   al  lang::vm::SlabAllocator::Alloc + 228
4   al  lang::vm::GcNew<Object> + 48
5   al  lang::vm::VM::IntrinsicChannelSelect(...)::$_0::operator()
```

abort forensics 事件环显示崩溃前最后 48 条事件是主循环 channelSelect 超时定时器的
正常 dispatch（tag=3，ctx 为堆帧指针）/cancel（tag=2）交替——调度活动无异象，
损坏在堆侧（被清扫后复用的对象/空闲链被 GC 或分配路径二次解引用）。

## 触发形状（stdlib-only，详见复现测试头注释）

1. 函数帧内 spawn 协程，闭包捕获共享实例（实例本体 + 其上的 channel）；
2. 协程停泊在 channelSelect 等待（原生 readRaw 停泊版本同样触发），300ms 后
   cancel + join，随后函数帧消亡；
3. 三个并发 method 协程（快速 select 轮询 / 信号等待 / 定时器 + 总线投递）持续运行；
4. 主循环高频 churn 带 dict attrs 的实例 + 字符串、排水总线、写 stdout；
5. `AL_GC_THRESHOLD=1` 放大窗口。

排除项：JIT 关闭仍崩；无需 lexer/tap/探针协议；无需额外调度压力（stress 只提高
命中率并前移崩溃时点）。共性 = **停泊中取消 + 所在帧消亡 + 共享实例闭包**。

## 候选根因（供排查）

- `GcCollector::TraceSlot` 的注释（gc.cc:464-472）已记录同类隐患：闭包非 GC 管理，
  捕获帧返回后 upvalue 关闭并离开 openUpvalues 链，捕获的 Object 若无其他根即被
  清扫，闭包内悬空 → double-free + slab freelist 损坏。现路径把"从 slot 可达的
  闭包"排入 markCallableStack_ 延迟处理，但"取消 + join 后残留的协程保存帧"是否
  仍可达、其 upvalue open→closed 翻转时序是否与清扫交错，未覆盖。
- 崩溃形状的核心是"取消停泊中协程"：取消/收尾路径（保存栈、结果槽、upvalue 闭包
  的释放顺序）与 GC safepoint（Site A 的 `MnEnterSafepointIfRequested` 帧）的交错
  值得优先排查。

## 复现测试

`tests/gc/test_gc_coro_cancel_frame_churn.al`（env 由 `.al.env` 钉定：
`AL_GC_THRESHOLD=1` + `AL_CO_SCHED_STRESS=on`；gc 类目 90s 预算内）。

## 蓝军验收（2026-09-30，macOS arm64 release，c25c3d10）

- 复现协议 8 连跑（env 钉定 `AL_GC_THRESHOLD=1` + `AL_CO_SCHED_STRESS=on`）：**8/8 干净完成**，
  修复前 2/8 SIGSEGV；全量套件 3 轮（含 gc 类目与 mem_suite 92-95s）全绿。
- 修复面核对：`59036c70`（stats 采样移至 Collect 末尾消 SweepPhase 无锁 unlink 竞窗；
  ReleaseAll 先清子槽再释放，对齐 SweepPhase 次序消析构 ~Slot GcUnref 悬挂）、
  `3dc4f44b`（线程缓存高水位回吐共享 freelist，消 M:N 主线程 GC 扫掠囤积 → RSS 随
  跨线程交接累积增长；`AL_SLAB_VERIFY` 诊断钉外来缓存指针）。
- 附带闭环：macOS mem_suite RSS 噪声咨询项（`3ef57319` 判定改对照分配器工件）。
