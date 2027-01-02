# issue_606: 协程完成路径的所有权窗口在状态发布为 DONE 之后才打开

- **类别**: 运行时 / 协程调度（`lang/c/vm/core/coro/slice.cc` 的两个 DONE 路径、`lang/c/vm/core/mn/scheduler.cc` 的 `FinishCoro`）
- **风险**: 中（并行调度下，完成路径的线程在发布 DONE 与打开所有权窗口之间被抢占时，另一个线程可以取得协程帧的所有权并
  在前者仍在写帧的时候释放它；窗口很窄，压力调度下才可能命中）
- **日期**: 2026-12-31
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-31 开发方审读发现并修复，待审计方验收）

## 现象与根因

`HeapFrame::sliceFinishing` 是完成路径的所有权窗口：`FinishCoro` 读到它为真时推迟所有权释放，避免在运行线程仍在写帧的时候
释放帧。两个 DONE 路径都先执行 `hf->ForceState(CORO_DONE)`，之后才 `sliceFinishing.store(true)`。交错如下：

1. 线程 A（运行者）在切片结束把状态置为 DONE，随后被抢占，还没有置位 `sliceFinishing`。
2. 线程 B（从队列取到同一帧的重复条目，或者清扫者）在锁内读到状态为 DONE，进入 `FinishCoro`，读到 `sliceFinishing == false`。
3. 线程 B 执行收尾与所有权的引用计数减一，帧可能在此被释放并投毒；线程 A 恢复后继续写 `hf->stackDepth`、清理提前唤醒、
   调用完成回调。

## 修复内容

两个 DONE 路径先置位 `sliceFinishing`，再发布 DONE。读到 DONE 的完成者因此必然读到已打开的窗口，推迟到运行者关闭窗口。

## 复现测试用例

无确定性的独立守卫：窗口是两次相邻存储之间的一次抢占。`tests/coroutine` 类目的重复运行与压力轮覆盖该路径。

## 验收标准

`tests/coroutine` 类目四轮通过；代码审读确认两个 DONE 路径的存储顺序。
