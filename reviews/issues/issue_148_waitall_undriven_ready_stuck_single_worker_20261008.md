# 148 — [runtime/single-worker] 无驱动 waitAll 完成后停在 ready 态不被重驱：单 worker 轮确定性失败

- **分类**: VM 运行时（M:N 单 worker 调度 × waitAll DONE bookkeeping）
- **风险**: 中（多 worker 与 stress 轮不受影响；single-worker 模式下回归门禁被阻塞）
- **日期**: 2026-10-08
- **状态**: resolved（2026-10-10 蓝军验收通过：W3 单 worker 轮在 win-host W2 全量三轮全绿——修复前 win-host 实测 5/5 确定性失败；macOS 三模式 39/39）

## 现象（实测，Windows 11，master 63f57a9d 与 ea737282 均复现）

`tests/coroutine/test_co_waitall_worker_park_observer.al` 在 `AL_CO_MAXPROCS=1`
单 worker 轮确定性失败（本次会话连续 5/5），主轮与 stress 轮通过。失败断言：

```
tests/coroutine/test_co_waitall_worker_park_observer.al:43:8: AssertionError:
    undriven waitAll worker finished (got ready)
    assert(w2.state == "done", ...)
```

场景即该用例的 Case 2（对 target 完成经 DONE bookkeeping 唤醒的回归钉子）：
`c`/`d` 分别 sleep 0.15/0.30 秒后完成，`w2 = co WaitAllWorker(c, d)` 无观察者
park；target 完成把 w2 从 WAITING 唤到 READY 后，0.60 秒观察窗内单 worker 运行时
没有再驱动它到完成——w2 停在 `ready`。

## 影响

- single-worker 回归轮在该用例上永远 FAIL（跨轮不一致），测试门禁失真。
- 单 worker 运行时下"READY 帧无驱动者"的唤醒丢失可能波及同类 park 路径
  （waitAny、结果观察者），需排查是否有同根因形态。

## 归因（A/B 证据）

- 修复 #147 的 stash A/B：干净 HEAD（无 #147 改动）二进制同样 3/3 失败，
  与 #147 的 eager 打印/dump 改动无关。
- 该用例正是当年 single-worker waitAll park 修复（observer park 化）的回归钉子，
  如今在 single-worker 上确定性转红，指向后续某个调度提交引入的回归或
  钉子自身对时序的假设被打破（w2 完成于 0.30s，assert 在 0.60s，窗口并不紧）。

## 复现

```powershell
# 直接复现（无需整套）：
$env:AL_CO_MAXPROCS = "1"
output\bin\al.exe tests\coroutine\test_co_waitall_worker_park_observer.al
# 预期（缺陷态）：exit 1，断言 "undriven waitAll worker finished (got ready)"
# 多 worker（默认）与 AL_CO_SCHED_STRESS=on 轮均 PASS，仅 single-worker 失败。
```

## 根因方向

1. 单 worker 运行时的 READY 唤醒路径：target 完成回调（FinishCoro →
   resultWaiters drain → EnqueueRunnable）入队后，单 worker 是否处于
   idle-pop 等待而未被 nudge（与 #139 泵归属同族的唤醒丢失形态）。
2. 或 waitAll 的 DONE bookkeeping 在单 worker 下走了与多 worker 不同的
   分支（park 未注册为 result waiter，靠完成扫描唤醒，而扫描节拍错过窗口）。
