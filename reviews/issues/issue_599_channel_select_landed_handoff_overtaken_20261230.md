# issue_599: channelSelect 落到自身接收条目上的交接值被缓冲区中更晚的值超越

- **类别**: coroutine channel（select 语义；`lang/c/vm/core/sync/channel.cc`）
- **风险**: 中（接收顺序违反 FIFO，是 #391 修复的残留；生产者与接收者在不同工作线程上运行时间歇出现，Linux 构建主机
  的全量套件主轮判负）
- **日期**: 2026-12-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方在 Linux 构建主机的全量套件中发现并修复，待审计方验收）

## 现象（Linux x86_64，release 构建，树 20e6703bb）

`tests/coroutine/test_channel_select_fifo_deadline.al` 第 2 段的断言 `strict FIFO order must hold under sustained
draining` 判负，报出的序列以 `..., 10, 12, 11, ...` 开头。Linux 全量套件主轮判负，单 worker、强制并行、stress 三个
模式轮通过；单独复跑约每 40 次判负 1 次。macOS 构建主机上未复现。

用通道模块的临时跟踪（`AL_CO_TRACE=1`）在约 100 次循环中捕获到一次，生产者协程运行在另一个工作线程上：

```
[CHV] select-enter resumed=0
[CHV]   entry hf=<main> consumed=0 hasValue=0     <- 注册窗口复查轮在锁下确认条目未被消费
[CHV] send-handoff v=11 buf=0 orph=0              <- 生产者把 11 交接给 main 的条目并唤醒 main
[CHV] send-buffer v=12 buf=0 orph=0
[CHV] send-buffer v=13 buf=1 orph=0
[CHV] sel-recv-buffer v=12                        <- main 的就绪扫描从缓冲区取走 12
[CHV] orphan-requeue v=11 seq=3 buf=1              <- 状态拆除时把 11 作为孤儿重新入队
[CHV] sel-recv-orphan v=11
```

跟踪是临时插桩，没有进入提交。

## 根因

两处缺陷叠加。

1. send 的交接不看通道上是否已有更早的值。缓冲区或孤儿队列非空时，send 仍然把新值直接交给第一个已登记的接收者，
   这个值比缓冲区里的值晚，接收者恢复后却先拿到它。
2. select 的注册窗口复查轮先在通道锁下确认自己的条目未被消费，然后释放锁，再进入就绪扫描。两次加锁之间，生产者可以把
   值落到条目上并继续向缓冲区发送。随后的就绪扫描只看缓冲区、孤儿队列与挂起的发送者，不看自己条目上已经落地的交接值，
   于是取走缓冲区头部更晚的值；状态拆除把条目上的交接值按投递序号重新入队。recv 主路径的重派发先取自己条目上的值，
   没有这个问题。

## 修复内容

- send 只在缓冲区与孤儿队列都为空时直接交接给接收者；否则按普通发送进入缓冲区或挂起，并唤醒已登记的接收者重新读取。
  recv 被无值唤醒时不再重新挂起，而是丢弃登记并重新按序读取通道（先孤儿队列、再缓冲区、最后才挂起）。
- select 的就绪扫描在通道锁内先取自己接收条目上已落地的交接值；它是通道上最早的值，优先于缓冲区与挂起的发送者。
- `lang/c/vm/channel_notes.h` 的不变量说明同步更新：交接只发生在通道为空时，已落地的交接值早于其后进入缓冲区的值。

## 复现测试用例

`tests/coroutine/test_channel_select_fifo_deadline.al`（修复前在 Linux 构建主机上约每 40 次单独复跑判负 1 次）。

## 验收标准

守卫在三个平台上单独复跑 300 次以上不出现判负；全量套件各轮通过。
