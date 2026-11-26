# Issue #104 — [协程/高] 退出期死锁：worker 停在结果等待 cv 上时 MnShutdownWorkers join 永久阻塞

- **分类**: 协程运行时（M:N 退出协议）
- **风险**: 高（主协程正常结束，但进程永不退出，也没有诊断输出）
- **日期**: 2026-09-28
- **状态**: resolved（2026-10-01 蓝军验收通过，`tofix_issue_104_resolved.md`。根因是 currentCoro_ 被无条件清空，导致 assist 循环空转，修复提交 c4897bb1）

## 复现

程序退出时，如果有一个观察协程仍停在 result 等待上（它观察的目标已经入队，但 worker
还没有执行完），并且主协程先到达程序末尾：

```al
function Sleeper2() { time.sleep(0.3); return 1 }
co function() {
  h = co Sleeper2()
  h.result      # 观察者停车在 MnWaitForResult 的 cv 上
}
# 主协程立即结束（不给观察对完成的机会）
```

## 证据（macOS sample，6s 处）

- 主线程：`VM::Run → MnShutdownWorkers → pthread_join`（等 worker 退出）
- worker 线程：`MnWorkerLoop → RunCoroSlice → InstLoadAttr → RunCoroUntilDone →
  MnWaitForResult`（cv，即条件变量，无限期等待目标完成）
- 目标仍在 sched 队列中，但 MnShutdownWorkers 已经设置停止标志，worker 不再出队，目标
  永远不会完成，cv 永远不会被唤醒，join 将永久等待

## 修复方向（供处置参考）

MnShutdownWorkers 先 drain（排空队列）：在设置停止标志之前，把 sched 队列中剩余的协程
全部执行完，或者对带 resultWaiter 的目标强制执行 finish。另一种做法是把 worker 的停止
检查放进 MnWaitForResult 的 cv 等待内部，给它加上 deadline（超时期限），并用停止标志
唤醒等待。
