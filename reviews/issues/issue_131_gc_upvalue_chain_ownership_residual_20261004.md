# Issue #131 — [GC/高·遗留] 取消停泊协程 + AL_GC_THRESHOLD=1 压力：MarkProcessOne 段错误残余（单 worker 下可确定性复现）

- **分类**: VM 运行时（GC / Upvalue 所有权 / 协程取消路径）
- **风险**: 高（进程 SIGSEGV 且无诊断输出。修复批次后崩溃率从 8/8 降到 2/10，仍非零）
- **日期**: 2026-10-04
- **状态**: resolved（2026-10-10 蓝军验收通过：守卫在 3 种模式下全部通过，全量套件全绿。
  原记录：upvalue 链三处缺口修复，随后又定位并修复两个独立根因（nursery 宽限与队列引用
  记账），全量套件五轮零失败）

## 复现

```bash
AL_CO_MAXPROCS=1 AL_GC_THRESHOLD=1 AL_CO_SCHED_STRESS=on timeout 120 output/bin/al tests/gc/test_gc_coro_cancel_frame_churn.al
# 一组 10 次：2/10 exit 139；修复批次前（提交 b7af5e6d 基线）8/8 exit 139。
# ASan（含修复批次）10/10 通过。
```

## 已定位并修复的三处所有权缺口（本批修复，见同提交）

upvalue 链的所有权在三处缺口上导致 UAF（use-after-free，释放后使用）：

1. **链拆分后停泊侧无引用**：协程切片结束停泊时，`hf->openUpvalues = E().openUpvalues_`
   使停泊链与调用方的恢复链（savedOpenUpvalues）共享节点。调用方弹出时，
   `CloseUpvaluesForFrame` 释放了唯一引用，reaper（后台回收线程）随后回收节点，
   停泊帧的链成为悬垂引用。修复：停泊时，对两条链交集内的节点调用 `retain()`。
2. **恢复执行后帧内链头指针陈旧**：恢复执行后 `hf->openUpvalues` 仍指向旧链头。帧内
   pop 的关闭操作更新的是 E() 链，帧字段指向已回收的节点，mark 遍历即发生 UAF。
   修复：恢复时置空该字段（链由 E() 持有，下次切片结束时重新停泊）。
3. **GC 释放帧时不关闭链**：`~HeapFrame` 不处理停泊链，留下悬垂 stackPtr 与泄漏。
   修复：析构时逐节点 close（物化 heapValue），再 release。

## 残余现象（已闭环：两个独立根因，先后修复）

"残余 2/10" 实际是两个叠加的独立缺陷，upvalue 修复只收窄了其中一个的表现：

### 根因 A（固定 AL_GC_THRESHOLD=1 的形态）：无根的半构造 GC 临时量被清扫

`GcNew` 注册对象后（OnAlloc 阈值触发收集时对象已在对象表上），ClearAllMarks
会清掉 GcNew 预置的 marked。仅以 C++ 局部变量持有、尚不可达的对象因此被 sweep
回收，典型例子是 channelSelect/recv 的 pair 构造：`List *pair = GcNew<List>()`
先分配，随后 `GcNew<Object>()` 触发收集，pair 还未被标记就被清扫。构造方随后
把已释放的指针挂到 wrapper 上（`pairObj->listData = pair`）。mark 阶段遍历
存活的 wrapper 时会踩到已释放的槽位（freelist 自环加上无效的 type），即出现
`MarkProcessOne -> listData` 签名的段错误。

修复：GcHeader 增加 `nursery` 位（利用 marked 之后的既有 padding，尺寸不变），
由 GcNew 置位。SweepPhase 对"自上轮 sweep 后新分配"的未标记对象豁免一轮：
字符串 sweep 的第二轮期间保持豁免，存活对象（survivor）遍历时清位。真正的
垃圾对象因此推迟一轮回收。该修复覆盖全部约 17 处"wrapper 与 companion 容器先后
GcNew 且无临时根"的同构窗口。

验证：固定 threshold=1 的形态 30/30 通过（修复前 5/30 段错误）。free-set 检测器
（FreeObject 记录已释放地址、MarkPush 查询）在带诊断的构建中 20/20 命中，修复后
25/25 不再报告。

### 根因 B（默认 GC、单 worker，即套件实际执行形态）：classify-rethrow 提前
消费队列引用

`RunCoroSlice` 的 classify-rethrow 分支（观察者经 .result/.wait 驱动收到故障）
在 rethrow 前执行了完整的 `FinishCoro`，其中包含队列所有权的 `GcUnref`，而此时
帧的 readyQueue_ 条目仍在队列里。后续 sweep 时，finishBookkeeping 因幂等而跳过
记账，只弹出条目。在中间窗口内，记账已完成的帧可能被释放，或者带着清空的栈被
重新切片。rotation 操作向已释放的内存写入，把槽位标签值覆盖进 exec/帧头，在同步
检查 `E().frameStack_[0].type` 处发生确定性段错误。诊断确认：rethrow 时
rc=4/inQueue=1/nativeParked=1，FinishCoro 后 rc=2，即队列引用已被消费而条目仍在。

修复：rethrow 路径改为只执行幂等的原语状态清理（`FinishCoroTeardownOnly`），
所有权释放、waiter 唤醒、registry prune 保留给队列 sweep 中的 FinishCoro。
二分定位结果：5177259d 不崩（0/12），到 be15f6c4（引入完整 FinishCoro 的提交）
变为 12/12 崩。

验证：默认 GC、单 worker 形态 20/20 通过（修复前 12/12 崩）。守护用例
`tests/gc/test_gc_coro_rethrow_queue_ref.al`（无 .env 固定参数，默认 GC，三模式）
在缺陷版本二进制上 8/8 失败，修复后全部通过。

### 附带发现（本单排查过程中）

- `.env` 边车命名错误：runner 只加载 `<test>.env`，而 churn（反复创建并丢弃
  对象）用例的边车此前命名为 `<test>.al.env`。因此套件从未真正固定 threshold=1，
  "套件单 worker 轮失败"实际是默认 GC 形态下的根因 B。文件已改名。
- `sorted(list, key=fn)` 的 key 结果临时根在 key 函数抛异常的路径上泄漏，只有
  happy path 才释放；已补充 catch 路径的释放。该缺陷长期表现为对象永生（对象驻留
  在根注册表中并持续被标记），不是悬空引用。

### 最终验证

- 全量套件（--fresh，五轮：默认 ×2 组 + 单 worker + stress）：
  379+1094+379+1080+244 = 3176 项全部通过，本单复现用例首次做到全轮通过。

## 关联

- 复现用例：`tests/gc/test_gc_coro_cancel_frame_churn.al`（.env 固定
  AL_GC_THRESHOLD=1 + AL_CO_SCHED_STRESS=on）
- 前案：`issue_113_gc_mark_corrupted_attrs_20260929.md`（已 resolved，但其复现脚本在
  单 worker + env 形态下从未真正清零；本单承接其未解决的残余问题）
