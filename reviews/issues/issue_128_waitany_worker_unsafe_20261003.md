# Issue #128 — [调度/正确性] waitAny 在 worker 内执行主线程泵体：裸迭代 readyQueue_ 数据竞争 + 缺 parkTeardown 排除 + 自旋

- **分类**: 协程运行时（调度器线程契约）
- **风险**: **高**（跨线程无锁访问 coordinator-only 队列 → 撕裂/OOB；READY-in-teardown 帧被空栈运行）
- **日期**: 2026-10-03
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×3 模式 + 全量套件绿）；原记录：修复 `77236e78` + `204089bd`：worker 上下文 waitAny 停泊化（WaitAnyWorker/WaitAnyParkState/teardown），阻塞泵淘汰；守护 test_co_waitany_worker_parallel / test_co_waitany_park_cancel_teardown / test_co_waitany_park_undriven_completion ×3 轮绿）

## 现象

`IntrinsicWaitAny`（vm.cc:22048-22153）无条件执行 legacy 主线程泵体：

1. `DrainPendingWakes()`（22079）与 `readyQueue_` 裸迭代（22087-22101）——
   违反 coordinator-only 契约（vm.h:3464-3475：worker push_back 与 main 迭代/弹出并发
   是 lost-element/OOB 危险）。worker 协程内调用 waitAny 即触发。
2. 派发判定（22092）缺 `RunCoroUntilDone` 的 parkTeardown 排除（22638-22639）：
   park 线程切片尾换栈窗口内被 waker 置 READY 的帧可在此被认领并以空栈运行
   （正是 worker pop drop 7820-7832 与 READY-arm 守卫防的 double-run 形态）。
3. 目标 WAITING 时仅 ProcessPosts/FireExpiredTimers（pumped=true）→ 永不进入
   并行 cv 等待 → 100% 自旋直至完成/超时。

`RunCoroUntilDone`（22514+）与 `IntrinsicWaitAll`（委托）均已正确分流，waitAny 独漏。

## 修复方向

waitAny 走与 RunCoroUntilDone 相同的 worker/main 分流（worker 侧多目标 MnWaitForResult
注册）；补 parkTeardown 排除；WAITING 时阻塞泵/sched cv 等待替代自旋。

## 复现

```bash
output/bin/al tests/coroutine/test_co_waitany_worker_parallel.al     # 功能守护（全轮）
# 竞争红：AL_CO_SCHED_STRESS=on 多轮 + TSan（Linux）放大 1/2 两点
```

## 关联

- `test_co_waitany_worker_parallel.al`（worker 内 waitAny 的功能契约：首完成索引/超时/目标完成）
