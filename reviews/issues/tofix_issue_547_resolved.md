# tofix_issue_547 — 每个取消请求最多推迟一个切片（#547）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-21 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_547_cancel_delivery_bound_busy_body_20261221.md`

## 根因

见发现单。切片起点的推迟条件只看"当前没有活跃的 try"，每个切片都会重新满足，没有任何
`try` 的协程体因此永远收不到取消。

## 修复内容

- `HeapFrame` 新增 `cancelDeferred`，记录本次取消请求已经用过一次推迟。`cancel()` 和
  `coScope` 超时时的快速失败在发出取消请求时把它清零。
- 切片起点的推迟条件增加"`cancelDeferred` 未置位"。首个切片等待第一个 `try` 帧的窗口同样
  置位 `cancelDeferred`：协程体在整个首个切片里没有安装任何 `try` 时，下一个切片在首条
  指令注入。投递因此不超过两个派发点，与 SPEC §14.2.3 一致。
- 围绕 `yield` 写了 `try` 的协程体不受影响：取消落在 `try` 区域之外时，仍然推迟到它的下一个
  裸 `yield` 处，由 `try` 捕获。
- SPEC §14.2.3 的注意事项按实测改写（见 `tofix_issue_544.md` 的同一处更正）。

## 守卫

`tests/coroutine/test_co_cancel_busy_body.al`；既有的
`tests/coroutine/test_co_cancel_yield_park_stress.al`（压力模式下围绕 `yield` 的捕获）和
`tests/coroutine/test_co_cancel_before_first_dispatch.al` 保持通过。

## 验证记录（macOS arm64，release 构建，2026-12-21）

- 修复前：发现单中的复现脚本在默认形态下不结束，`timeout 15` 返回 124。
- 修复后：同一脚本立即以退出码 1 结束（取消已投递，没有人观察，按未观察故障处理）。
  `test_co_cancel_busy_body.al` 在单执行器形态、并行形态和 `AL_CO_SCHED_STRESS=on` 下都通过。

## 审计方验收记录（2026-12-30）

审计方守卫 `tests/coroutine/test_co_cancel_busy_body.al` 在四种调度模式下通过。
