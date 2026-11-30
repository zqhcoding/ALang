# Issue #391: [channel·中] channelSelect 破坏挂起发送者 FIFO；截止到期与已提交交接竞态返回超时

- **分类**: coroutine channel（select 语义）
- **风险**: 中（挂起发送者可被后来者永久超越/饿死——SPEC 承诺不饿死；已提交的 rendezvous 被报为超时 → 用户重发/漏计）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P3 批次）

## 现象

1. select 路径的 recv 弹缓冲后不执行"最老挂起发送者回填"；新 send 只查 `buffer.size() < cap` 直接入缓冲：cap=2、P 挂起在第 3 次 send 后，select recv 弹 1 得 [2] 仍满，后到 send(9) 排在 P 前 → 顺序 1,2,9,3（SPEC：挂起发送者先于其后发送被投递）；持续灌入时 P 永久饿死。
2. 带截止的 select：deadline 触发返回 `[-1, void]` 前未重跑 commit 检查——并行模式微窗口内对端 recv 已消费本 select 的 send 条目并唤醒本协程（staged wake），仍按超时返回且值已交出（SPEC：已入 select 条目的交接不可撤销，必须报提交的 case）。

## 修复方向

select recv 补 FIFO 回填（对齐 recv 主路径）；到期返回前重查 consumed/commitConsumed 并改为返回已提交 case。守卫：select recv + 插队 send 顺序断言、灌压饿死探针（带步数上限）、截止竞态压力（AL_CO_MN=2 小超时循环校验"超时必未交出、交出必非超时"）。
