# tofix_issue_525 — 孤儿值派发给普通停靠 recv 后被取消即销毁（#476 修复的丢失面）

- **状态**: tofix（2026-12-19 开发方修复，待审计方验收；守卫的场景前提存在环境依赖，
  见「守卫」一节，待审计方复核）
- **对应缺陷单**: `reviews/issues/issue_525_orphan_plain_recv_cancel_loss_20261219.md`

## 根因

代码层缺陷与发现单一致：`ChannelDetachParked` 的 recvWaiter 分支对已派发
（hasValue=true）的条目直接 `ChannelUnpin` 后擦除——发送方已完成、值存在过、
无人能收到，违反 §14.12 不丢失契约。select 拆除路径
（`ChannelSelectDeregisterAll`）对同形态条目按送达序号回填孤儿队列，普通停靠
recv 的取消/废弃清理路径没有同一纪律。

## 修复

`lang/c/vm/core/sync/channel.cc` `ChannelDetachParked` 的 recvWaiter 清理改用与
select 拆除相同的扫断重扫纪律与回填契约：hasValue 条目取值与送达序号后清槽擦除，
经 `ChannelRequeueOrphanValue` 按序回填孤儿队列（回填会立即把最老的值派发给
其他未消费的停靠接收者，因此扫断重扫代替持迭代器跨变更）。recv/tryRecv 的孤儿
队列先取路径（#476 已建）保证回填值对后续接收立即可见。

## 守卫

`tests/coroutine/test_co_channel_orphan_plain_recv_cancel.al`（审计方守卫，
未改动）。守卫的场景前提存在环境依赖，实测证据如下：

- 守卫的对照组（`r.wait(2000)` 返回 42）证明 r 在 cancel 之前已恢复并消费了值；
  开发方环境的插桩复跑同序：`parked recv consumed value` 打印出现在 cancel
  之前，cancel 注入路径（`slice.cc` 的 `cancelInjectPending` 分支）从未执行
  （对已完成协程的 cancel 是 no-op）。此时值的去向是 r 的结果（无丢失），
  `tryRecv` 返回空形态 `[void, false]`，守卫第 40 行断言以
  `wrong value recovered: [void, false]` 失败——与发现单记录的 RED 形态一致。
- 缺陷窗口（cancel 落在派发与恢复之间）要求 cancel 注入发生时条目仍带值；
  该窗口是否命中取决于调度在 `sleep(0.2)` 期间是否派发了 READY 的 r，属环境
  时序。窗口命中时旧代码销毁值（发现单立案形态），修复后该窗口的清理路径改为
  回填，`tryRecv` 立即可收。
- 请审计方复核守卫场景的确定性（例如把 cancel 放到能抢先于 r 恢复的调度点），
  或确认环境时序差异下的验收口径。

## 验证记录（macOS arm64，release 构建，2026-12-19）

- 代码路径核对：修复前 `ChannelDetachParked` 的 hasValue 分支为
  `ChannelUnpin(it->value)` + 擦除（销毁）；修复后按序回填（与 select 拆除
  同纪律）。
- 聚焦回归：`bash tests/run.sh --only coroutine` 除其他独立立案单的 RED 守卫
  （#530/#529 与本单守卫）外零失败；#476 的孤儿顺序守卫
  `test_co_channel_select_orphan_order.al` 保持 PASS。
- 平台维度：两台远端主机的 coroutine 类目复跑在修复批次 bundle 验证轮执行。
