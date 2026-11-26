# Issue #97 — [协程/低] wg.add() 负 delta 使计数器跌破 0 静默接受（Go 为 panic）

- **分类**: 协程同步原语（waitGroup）
- **风险**: **低**。计数器为负后的行为是静默的：wait() 立即返回、done() 抛 ValueError。
  状态可恢复，但违反与 Go 一致性的声明。
- **日期**: 2026-09-28
- **状态**: resolved（2026-09-29 蓝军验收通过，证据见 stage75_coro_report.md §9）

## 现象（实测）

```al
wg = waitGroup()
wg.add(-1)      # 计数器 0 → -1，无任何错误
```

SPEC 13.10："负 delta 使计数器降至 0 时唤醒所有等待者（**与 Go sync.WaitGroup.Add 一致**）"。
Go 的 `Add` 在计数器变负时 panic（"sync: negative WaitGroup counter"）。ALang 实现
（`vm.cc:4856-4869`）没有对 `counter += delta` 的结果做负值检查：`done()` 的下溢有检查
（`vm.cc:4871-4875`，ValueError ✓），`add()` 没有。计数器为负后：

- `wait()` 立即返回（`counter > 0` 为假，走 fast path）；
- 后续 `done()` 抛 ValueError（可恢复）；
- `add(-2)` 从 0 跨零唤醒等待者的合规路径不受影响（已入库的守卫
  `tests/coroutine/test_audit_waitgroup.al`）。

## 修复方向

在 `add` 路径补 `data->counter < 0` 检查并抛 ValueError（与 done 对齐），或修订 SPEC
声明 add 允许计数器暂时为负。二选一，倾向前者（与 Go 声明一致、与 done 对称）。

## 复现

`/tmp/opencode/probe_waitgroup.al`（W4 段：`add below zero no error`）。
