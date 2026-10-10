# Issue #131 — [GC/高·遗留] 取消停泊协程 + AL_GC_THRESHOLD=1 压力：MarkProcessOne 段错误残余（单 worker 确定性）

- **分类**: VM 运行时（GC / Upvalue 所有权 / 协程取消路径）
- **风险**: **高**（进程 SIGSEGV 无诊断；修复批次后 8/8 → 2/10，仍非零）
- **日期**: 2026-10-04
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×3 模式 + 全量套件绿）；原记录：upvalue 三孔修复 + 后续两轮根因闭环：nursery 宽限 + 队列引用账目；全量套件五轮零失败）

## 复现

```bash
AL_CO_MAXPROCS=1 AL_GC_THRESHOLD=1 AL_CO_SCHED_STRESS=on timeout 120 output/bin/al tests/gc/test_gc_coro_cancel_frame_churn.al
# 一组 10 次：2/10 exit 139；修复批次前（提交 b7af5e6d 基线）8/8 exit 139。
# ASan（含修复批次）10/10 通过。
```

## 已定位并修复的孔（本批修复，见同提交）

upvalue 链的所有权在三处缺口上导致 UAF：

1. **链拆分无引用**：协程切片结束停泊时 `hf->openUpvalues = E().openUpvalues_`
   与调用方恢复链（savedOpenUpvalues）共享节点；调用方弹出时
   `CloseUpvaluesForFrame` 释放唯一引用 → reaper 回收 → 停泊帧链悬垂。
   修复：停泊时对 ∩ saved 的节点 `retain()`。
2. **恢复后陈旧头副本**：恢复执行后 `hf->openUpvalues` 仍指向旧链头；帧内
   pop 的关闭更新的是 E() 链，帧字段指向已回收节点，mark 遍历即 UAF。
   修复：恢复时置空该字段（链由 E() 持有，下次切片结束重新停泊）。
3. **GC 释放帧不关闭链**：`~HeapFrame` 不处理停泊链，悬垂 stackPtr 与泄漏。
   修复：析构时逐节点 close（物化 heapValue）+ release。

## 残余现象（已闭环——两个独立根因，先后修复）

"残余 2/10" 实为两个叠加的独立缺陷类，upvalue 修复只收窄了其一：

### 根因 A（钉住形态 AL_GC_THRESHOLD=1）：无根的半构造 GC 临时量被扫

`GcNew` 注册对象后（OnAlloc 阈值触发收集时已在对象表上），ClearAllMarks
会清掉 GcNew 预置的 marked；仅以 C++ 局部变量持有、尚不可达的对象（典型：
channelSelect/recv 的 pair 构造——`List *pair = GcNew<List>()` 先分配，
随后 `GcNew<Object>()` 触发收集，pair 未标记即被扫）被 sweep 回收，构造
方随后把已释放指针挂到 wrapper 上（`pairObj->listData = pair`）。mark 阶段
遍历活 wrapper 时踩已释放槽位（freelist 自环 + 垃圾 type），即
`MarkProcessOne -> listData` 签名的段错误。

修复：GcHeader 增加 `nursery` 位（利用 marked 后既有 padding，尺寸不变），
GcNew 置位；SweepPhase 对"自上轮 sweep 后新分配"的未标记对象豁免一轮
（字符串 second pass 期间保持豁免，survivor 遍历时清位），真垃圾晚一轮回收。
覆盖全部约 17 处"wrapper 与 companion 容器先后 GcNew 且无临时根"的同构窗口。

验证：钉住形态 30/30 通过（修复前 5/30 段错误）；free-set 检测器
（FreeObject 记录已释放地址、MarkPush 查询）在带诊断构建 20/20 命中 →
修复后 25/25 静默。

### 根因 B（默认 GC、单 worker：套件实际执行形态）：classify-rethrow 提前
消费队列引用

`RunCoroSlice` 的 classify-rethrow 分支（观察者经 .result/.wait 驱动收到
故障）在 rethrow 前跑了完整 `FinishCoro`——含队列所有权 `GcUnref`——而帧的
readyQueue_ 条目仍在队列。后续 sweep 以 finishBookkeeping 幂等跳过记账后
仅弹条目；中间窗口内记账已闭合的帧可被释放（或以清空的栈被重切片），
rotation 操作已释放内存，把槽位标签值涂进 exec/帧头（同步检查
`E().frameStack_[0].type` 处确定性段错误）。诊断确认 rethrow 时
rc=4/inQueue=1/nativeParked=1，FinishCoro 后 rc=2——队列引用已被消费而
条目仍在。

修复：rethrow 路径改为只跑幂等的原语状态清理（`FinishCoroTeardownOnly`），
所有权释放/waiter 唤醒/registry prune 留在队列 sweep 的 FinishCoro。
二分定位：5177259d 干净（0/12）→ be15f6c4（引入完整 FinishCoro 的提交）
12/12 崩。

验证：默认 GC 单 worker 20/20 通过（修复前 12/12 崩）；守护用例
`tests/gc/test_gc_coro_rethrow_queue_ref.al`（无 .env 钉住，默认 GC，
三模式）在缺陷二进制 8/8 红、修复后全绿。

### 附带发现（本单排查过程中）

- `.env` 边车命名错误：runner 只加载 `<test>.env`，而 churn 用例的边车
  此前命名为 `<test>.al.env`——套件从未真正钉住 threshold=1，"套件单
  worker 轮失败"实为默认 GC 形态的根因 B。已改名。
- `sorted(list, key=fn)` 的 key 结果临时根在 key 函数抛异常路径泄漏
  （happy path 才释放）；已补 catch 释放。长期为永生泄漏（滞留注册持续
  标记），非悬空。

### 最终验证

- 全量套件（--fresh，五轮：默认×2 组 + 单 worker + stress）：
  379+1094+379+1080+244 = 3176 项全部通过，含本单复现用例首次全轮通过。

## 关联

- 复现用例：`tests/gc/test_gc_coro_cancel_frame_churn.al`（.env 固定
  AL_GC_THRESHOLD=1 + AL_CO_SCHED_STRESS=on）
- 前案：`issue_113_gc_mark_corrupted_attrs_20260929.md`（已 resolved，但
  复现脚本在单 worker + env 下从未真正清零；本单承接残余）
