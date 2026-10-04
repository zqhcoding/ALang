# Issue #131 — [GC/高·遗留] 取消停泊协程 + AL_GC_THRESHOLD=1 压力：MarkProcessOne 段错误残余（单 worker 确定性）

- **分类**: VM 运行时（GC / Upvalue 所有权 / 协程取消路径）
- **风险**: **高**（进程 SIGSEGV 无诊断；修复批次后 8/8 → 2/10，仍非零）
- **日期**: 2026-10-04
- **状态**: open（修复批次已收窄；残余 2/10 概率崩溃待根因）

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

## 残余现象（待查）

release 二进制仍 2/10 SIGSEGV；ASan 稳定通过（10/10，含 26 万深度
reap-ring 探针，mark 遍历未命中已回收 upvalue——残余崩溃路径未触及
upvalue 链）。崩溃签名：

```
GcNew<ExceptionInfo> -> OnAlloc -> HandleGcThreshold -> MarkProcessOne
SIGSEGV（exception: unhandled exception in coroutine: coroutine cancelled）
```

- 触发上下文：被取消协程的故障在 ALang catch 处转换 ExceptionInfo 槽时
  触发 GC，mark 遍历到损坏帧。怀疑同类的「帧内可变链字段的陈旧副本」
  （exceptionHandlers_ / stack / resultWaiters 之外的路径）。
- 根因方向：mark 阶段遍历的所有帧内链字段需要「恢复即置空、停泊即刷新、
  析构即清账」的同一纪律；或 mark 侧对 chain 字段做 epoch 校验。

## 关联

- 复现用例：`tests/gc/test_gc_coro_cancel_frame_churn.al`（.env 固定
  AL_GC_THRESHOLD=1 + AL_CO_SCHED_STRESS=on）
- 前案：`issue_113_gc_mark_corrupted_attrs_20260929.md`（已 resolved，但
  复现脚本在单 worker + env 下从未真正清零；本单承接残余）
