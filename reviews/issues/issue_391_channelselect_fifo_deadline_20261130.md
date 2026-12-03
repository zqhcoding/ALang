# Issue #391: [channel·中] channelSelect 破坏挂起发送者 FIFO；截止到期与已提交交接竞态返回超时

- **分类**: coroutine channel（select 语义）
- **风险**: 中（挂起发送者可被后来者永久超越/饿死——SPEC 承诺不饿死；已提交的 rendezvous 被报为超时 → 用户重发/漏计）
- **日期**: 2026-11-30
- **状态**: resolved（2026-11-30 修复；fix `b7719685`）

## 现象

1. select 路径的 recv 弹缓冲后不执行"最老挂起发送者回填"；新 send 只查 `buffer.size() < cap` 直接入缓冲：cap=2、P 挂起在第 3 次 send 后，select recv 弹 1 得 [2] 仍满，后到 send(9) 排在 P 前 → 顺序 1,2,9,3（SPEC：挂起发送者先于其后发送被投递）；持续灌入时 P 永久饿死。
2. 带截止的 select：deadline 触发返回 `[-1, void]` 前未重跑 commit 检查——并行模式微窗口内对端 recv 已消费本 select 的 send 条目并唤醒本协程（staged wake），仍按超时返回且值已交出（SPEC：已入 select 条目的交接不可撤销，必须报提交的 case）。

## 修复方向

select recv 补 FIFO 回填（对齐 recv 主路径）；到期返回前重查 consumed/commitConsumed 并改为返回已提交 case。守卫：select recv + 插队 send 顺序断言、灌压饿死探针（带步数上限）、截止竞态压力（AL_CO_MN=2 小超时循环校验"超时必未交出、交出必非超时"）。

## 修复记录（2026-11-30）

- `lang/c/vm/core/sync/channel.cc` select 路径 recv：弹出缓冲值后按 FIFO 取最老未消费 send 条目回填到空槽（pin 随槽转移，条目值置 Void、consumed 置位并 CoroUnblock；被回填条目的消费清理见值为 Void 跳过二次 Unpin）。后到 send 无法再越过已挂起发送者。
- 截止到期改为 `resolveDeadlineCases` 终态裁决，两处终态返回（到期 + resume 路径的已到期）统一走它：逐 case 在 `data->mu` 下判定——条目已被消费即已提交交接（send 侧 closedWake 优先报 channel closed；recv 侧搬运值后报该 case），未消费则在锁内擦除条目，保证"超时 ⟹ 未交付、交付 ⟹ 报提交 case"恰一成立。无截止路径行为不变。
- 守卫 `tests/coroutine/test_channel_select_fifo_deadline.al` 三段：FIFO 顺序断言（挂起发送者先于后到 send 投递）、400 轮灌压防饿死（生产者步数上限）、双 sweep 截止一致性（AL_CO_MN 覆盖下"超时必未交出"矩阵）；单 worker 唤醒延迟按有界轮询等待。
- 验证：单测 MN=0/MN=2 各 6 次连过；`bash tests/run.sh --only coroutine` 全绿（含 4 轮 round）。
