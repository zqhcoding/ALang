# tofix_issue_606 — 完成路径先打开所有权窗口再发布 DONE（#606）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-31 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_606_done_path_window_after_done_publish_20261231.md`

## 修复内容

`lang/c/vm/core/coro/slice.cc` 的异常完成路径与正常完成路径：`sliceFinishing.store(true)` 移到 `ForceState(CORO_DONE)` 之前。

## 守卫

`tests/coroutine` 类目四轮（回归覆盖）；窗口为两次相邻存储之间的抢占，没有确定性守卫。

## 验证记录（2026-12-31）

- macOS arm64：`tests/coroutine` 类目四轮通过。

## 审计方验收记录（2027-01-02）

修复经代码审读确认：异常完成路径与正常完成路径都先置位 `sliceFinishing`，再发布 `CORO_DONE`。`tests/coroutine` 类目在三平台
套件运行的每一轮通过；Linux x86_64 ThreadSanitizer 构建上 `test_co_mutex_atomic_contract.al` 与
`test_channel_select_fifo_deadline.al` 没有数据竞争报告。
