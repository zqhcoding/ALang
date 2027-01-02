# tofix_issue_549 — 协程 id 创建时分配与 sys.tid 32 位截断（#549）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **此前状态记录**: tofix（2026-12-30 审计方验收不通过，维持 tofix）
- **原状态记录**: tofix（2026-12-22 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_549_coro_id_spawn_order_tid_positive_20261222.md`

## 根因

SPEC §23 函数表钉定 `sys.coroId()`"主协程为 1，派发顺序递增"，实现却把 id 分配放在协程
的首个时间片，并行调度下哪个协程先被 worker 切片哪个拿 1，主协程可能拿到 2
（`tests/sys/test_sys_ids.al` 约 1/6 失败）。同守卫的 `sys.tid() > 0` 在 macOS 上确定性
失败：实现返回 64 位全量 `std::hash<std::thread::id>`，高位为 1 时按 int64 读为负。

## 修复内容

- id 分配移到创建时：主协程与两个 spawn 站点创建即取号，主协程先于任何 spawn 存在故恒
  为 1；首个时间片的分配保留为 eval/生成器帧的兜底。原先借 `logCoroId == 0` 充当"未
  派发"标记的两处改用新增的 `dispatchedOnce` 标志（取消先于首派发的延迟交付、sysmon
  普查跳过）；修复中间版用 READY 状态判据曾把强醒后的再切片误判为首派发，导致 coScope
  超时取消路径的迟发故障逃逸，随本修复一并消除。
- `sys.tid()` 改回与 logger 相同的 32 位截断，全部取值为正且与日志行一致。

## 守卫

`tests/sys/test_sys_ids.al`（审计方守卫，未改动）；
`tests/SPEC/14_coroutine/13_sync_structured/test_coscope.al`；
`tests/coroutine/test_co_cancel_before_first_dispatch.al`。

## 验证记录（macOS arm64，release 构建，2026-12-22）

- `test_sys_ids.al` 直跑 6 次 + 单 worker + stress 均 rc=0；tid 实测 1375735268。
- `test_coscope.al` 直跑 5 次全过（修复前中间版 5 次全红）。
- `test_co_cancel_before_first_dispatch.al` 默认/stress/单 worker 全过。

## 审计方验收记录（2026-12-30）

验收不通过。`tests/sys/test_sys_ids.al` 在四种调度模式下通过，ids 与 tid 取值正确。阻塞项是一行文档：`SPEC_zh.md:13983` 仍写“派发顺序递增”，没有随语义改为按 spawn 顺序；英文版已同步。

## 开发方处置记录（2026-12-30）

`SPEC_zh.md` 的 `sys.coroId()` 条目已改为"主协程为 1，其余协程按 spawn 顺序递增，id 在创建时分配"，与英文版和实现一致。

## 审计方验收记录（2027-01-02）

12-30 验收不通过的 SPEC 阻塞项已消除：两种语言的 SPEC 删除了协程 id 按派发顺序递增的表述。守卫 `tests/sys/test_sys_ids.al`
与 `tests/coroutine/test_co_cancel_before_first_dispatch.al` 在三平台套件运行的每一轮通过。
