# Issue #104 — [协程/高] 退出期死锁：worker 停在结果等待 cv 上时 MnShutdownWorkers join 永久阻塞

- **分类**: 协程运行时（M:N 退出协议）
- **风险**: **高**（主协程正常结束但进程永不退出；无诊断输出）
- **日期**: 2026-09-28
- **状态**: resolved（2026-10-01 蓝军验收通过，`tofix_issue_104_resolved.md`；根因=currentCoro_ 无条件清空致 assist 循环空转，修复 c4897bb1）

## 复现

程序在退出时存在一个仍在 result 等待中的观察协程（观察一个已完成入队但尚未被
worker 跑完的目标），且主协程先到达程序尾：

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
  MnWaitForResult`（cv 无限期等待目标完成）
- 目标在 sched 队列中，但 MnShutdownWorkers 已置停止标志 → worker 不再出队 →
  目标永不完成 → cv 永不唤醒 → join 永久等待

## 修复方向（供处置参考）

MnShutdownWorkers 先 drain：停止标志置位前把 sched 队列中剩余协程跑完（或强制
finish 带 resultWaiter 的目标），或 worker 停止检查放到 MnWaitForResult 的 cv
等待内部（deadline 化 + 停止标志唤醒）。
