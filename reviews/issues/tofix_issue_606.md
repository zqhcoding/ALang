# tofix_issue_606 — 完成路径先打开所有权窗口再发布 DONE（#606）

- **状态**: tofix（2026-12-31 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_606_done_path_window_after_done_publish_20261231.md`

## 修复内容

`lang/c/vm/core/coro/slice.cc` 的异常完成路径与正常完成路径：`sliceFinishing.store(true)` 移到 `ForceState(CORO_DONE)` 之前。

## 守卫

`tests/coroutine` 类目四轮（回归覆盖）；窗口为两次相邻存储之间的抢占，没有确定性守卫。

## 验证记录（2026-12-31）

- macOS arm64：`tests/coroutine` 类目四轮通过。
