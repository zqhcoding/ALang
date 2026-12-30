# Issue #525: [channel·中高] 孤儿值派发给普通停靠 recv 后，该 recv 取消即销毁值（#476 修复的丢失面）

- 类别：并发/通道
- 风险：中高（发送方已成功返回、值存在过、无人能收到——违反 §14.12 丢失契约）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-21 开发方补充修复，待审计方验收；修复记录见 reviews/issues/tofix_issue_525.md，守卫已改为确定性构造并按 SPEC §14.12 的不丢失契约断言）

## 现象（实测，macOS arm64 release，default 模式）

孤儿工厂形状（select 提交 send 案、recv 侧载荷转孤儿）+ 一个先于孤儿停靠的普通 `recv()` 协程：

- 孤儿创建后 `chOut.len == 0`（值已立即派发给普通 recv r）——对照组 `r.wait(2000)` 返回 42，证明派发发生；
- `r.cancel()` 之后 `len==0`、`tryRecv()==void`、40 次 × 20ms 轮询无值——**42 被销毁**，发送方 `send` 已成功完成。

select 条目拆除路径会按序号回填孤儿队列（`ChannelSelectDeregisterAll`），普通 recv 的完成/取消簿记路径（`ChannelDetachParked` recvWaiter 分支，`lang/c/vm/core/sync/channel.cc:295-304`）直接 `ChannelUnpin(it->value)` 后 erase，无回填。

## 复现测试用例

`tests/coroutine/test_co_channel_orphan_plain_recv_cancel.al`（守卫已写入仓库，当前 RED：`wrong value recovered: [void, false]`）。

## SPEC 引用

§14.12（通道与 select：不丢失任何值）；#476 修复声明"取消的投递按送达序号回到孤儿队列，recv/tryRecv/channelSelect/len 在缓冲区之前先取孤儿队列"——普通 recv 的取消未覆盖。

## 源码证据

`lang/c/vm/core/sync/channel.cc:295-304`（recvWaiter 分支无回填）；对照 `:210-216`（select 条目有重排队）、`:128-149`（ChannelDispatchOrphans 不区分 select 条目与普通 recv 条目）。

## 影响

select 工厂 + 兜底消费者的常见组合里，兜底消费者被取消时吞值；上游 goroutine 式错误处理（cancel 所有 worker）会周期性丢消息。

## 修复方向

`ChannelDetachParked` 的 recvWaiter 分支对 hasValue 条目按送达序号回填孤儿队列（与 select 拆除同纪律），或派发时只投递给"取消安全"的接收者类别。
