# 148 — [runtime/single-worker] 无驱动的 waitAll 完成后停在 ready 态、不再被驱动：单 worker 轮确定性失败

- **分类**: VM 运行时（M:N 单 worker 调度 × waitAll DONE bookkeeping）
- **风险**: 中（多 worker 与 stress 轮不受影响；single-worker 模式下回归门禁被阻塞）
- **日期**: 2026-10-08
- **状态**: resolved（2026-10-10 蓝军验收通过：W3 单 worker 轮在 Windows 主机上随 W2 全量三轮全部通过。修复前在 Windows 主机实测 5/5 确定性失败；macOS 三模式 39/39）

## 现象（实测，Windows 11，master 63f57a9d 与 ea737282 均复现）

`tests/coroutine/test_co_waitall_worker_park_observer.al` 在 `AL_CO_MAXPROCS=1`
单 worker 轮确定性失败（本次会话连续 5/5），主轮与 stress 轮通过。失败断言：

```
tests/coroutine/test_co_waitall_worker_park_observer.al:43:8: AssertionError:
    undriven waitAll worker finished (got ready)
    assert(w2.state == "done", ...)
```

场景就是该用例的 Case 2（防止回归的固定用例，盯的是 target 完成后经 DONE bookkeeping
唤醒的路径）：`c`/`d` 分别在 sleep 0.15/0.30 秒后完成，`w2 = co WaitAllWorker(c, d)` 没有
观察者、进入 park。target 完成把 w2 从 WAITING 唤到 READY 后，在 0.60 秒的观察窗口内，
单 worker 运行时没有再驱动它到完成，w2 一直停在 `ready`。

## 影响

- single-worker 回归轮在该用例上始终 FAIL（跨轮结果不一致），测试门禁失真。
- 单 worker 运行时下"READY 帧没有驱动者"这类唤醒丢失，可能波及同类 park 路径
  （waitAny、结果观察者）。需要排查是否存在同一根因的其他形态。

## 归因（A/B 证据）

- 对修复 #147 的 stash 做 A/B 对照：不含 #147 改动的干净 HEAD 二进制同样 3/3 失败，
  说明与 #147 的 eager 打印/dump 改动无关。
- 该用例正是当年 single-worker waitAll park 修复（observer park 化）的防回归固定用例，
  如今在 single-worker 上确定性转为失败，说明后续某个调度提交引入了回归，或者
  该用例自身依赖的时序假设被打破（w2 完成于 0.30s，assert 在 0.60s，窗口并不紧）。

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
   resultWaiters drain → EnqueueRunnable）入队后，单 worker 是否正处于
   idle-pop 等待而没有被 nudge（与 #139 的泵归属问题同族的唤醒丢失形态）。
2. 或者 waitAll 的 DONE bookkeeping 在单 worker 下走了与多 worker 不同的
   分支（park 未注册为 result waiter，靠完成扫描唤醒，而扫描节拍错过了窗口）。
