# Issue #92: [协程/高] 并行运行时互查 .result 永久忙等：环检测结构性不可达

- **分类**: 协程运行时（M:N / 等待环检测）
- **风险**: 高（纯 ALang 代码即可触发进程永久 livelock（活锁，持续空转无法前进）；检测机制存在，但在该时序下探测不到）
- **日期**: 2026-09-28
- **状态**: resolved（2026-09-29 审计方验收通过，证据见 stage75_coro_report.md §9）

## 现象

两个协程互相观察对方 `.result`（经 channel 交换句柄，确定性构造）→ 进程永久挂死，
CPU 空转。`sample` 栈证据：

- 主线程：`Run → RunCoroUntilDone → RunCoroSlice → InstLoadAttr → RunCoroUntilDone → cv.wait_until`（assist 等待）
- 一个 worker：`RunCoroSlice → InstLoadAttr → RunCoroUntilDone(+560) → MnPullIfQueued → sched mutex 自旋`
- 其余 worker：`MnWorkerLoop → cv.wait` 空闲

## 根因

`RunCoroUntilDone` 的 worker 调用方 assist 循环（`vm.cc:21649-21680`）对
`hf->state == CORO_RUNNING` 的目标没有任何分支：不 WAITING、不 READY/SUSPENDED、
不可 pull，空转继续。互等场景中 A 观察 B（B RUNNING）、B 观察 A（A RUNNING），
双方都卡在 assist 自旋，永远到不了 `MnWaitForResult`（vm.cc:7685）里的
`resultPinFor` 环检测注册点（vm.cc:7703-7724）。检测代码本身正确，但结构上不可达：

- 单 worker 路径有等价守卫：`vm.cc:21638-21641`（`!mnParallel_ && hf->state == CORO_RUNNING` → 抛环错误）；
- 并行路径缺失同一守卫。实测检测是否触发纯看时序（一方在另一方进入 assist 前完成注册才能命中）。

自观察守卫（`vm.cc:21629-21632`）工作正常（确定性触发）。

## 复现

```al
exch = channel(0)
function PeerWait() { other = exch.recv(); return other.result }
pa = co PeerWait()
pb = co PeerWait()
exch.send(pb)
exch.send(pa)
pa.result   # 永久挂死（交叉/自配两种句柄分配结局均应可检测或快速失败）
```

探针 `/tmp/opencode/bisect_cycle.al`（实测 30s+ 不退出，栈见上）。

## 修复方向（供开发方参考）

assist 循环对 `CORO_RUNNING` 目标加判定：目标正被"我"运行（或目标的观察者链指向我）→
立即抛环错误；或把"进入观察"标记（observing flag）在 assist 循环前落到 observer 帧上，
使 resultPinFor 链在自旋阶段即可闭合。Go 对应行为：`fatal error: all goroutines are asleep`。

## 复现测试

`tests/coroutine/test_audit_variants.al` 只固定了自观察守卫（互等环因挂死不可入套件）。
