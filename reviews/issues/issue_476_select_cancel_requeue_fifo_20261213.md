# Issue 476: [语言运行时/中] channelSelect 被取消后，已送达的值被排到缓冲区末尾，破坏先进先出

- **分类**: 语言运行时（channel / channelSelect 取消路径）
- **风险**: 中。数据不丢失，但同一个通道上的接收顺序会错乱：后发送的值先被收到。只在“值已送达某个停靠在 channelSelect 上的协程，该协程还没恢复就被取消”时出现，依赖时序，出现概率低。
- **日期**: 2026-12-13
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: open

## 现象（实测）

`tests/gc/test_gc_slab_cache_walk_select_cancel.al` 断言主通道上收到的 `seq` 严格递增，失败时的输出是：

```
AssertionError: FIFO violated or duplicate: seq=9 last=18
```

生产者只按 0 到 399 的顺序发送，主协程却先收到 18，再收到 9。

| 构建 | 环境 | 结果 |
|---|---|---|
| ASan | `AL_CO_MN=0 AL_GC_THRESHOLD=1 AL_CO_SCHED_STRESS=on` | 12 次中 8 次失败，失败信息相同 |
| ASan，本次修复之前的代码 | 同上 | 12 次中 11 次失败，失败信息相同 |
| release，本次修复之前的代码 | 同上 | 12 次中 1 次失败 |

最后一行说明问题早于当前工作树的改动。release 构建下出现概率低，所以常规测试轮大多看不到；ASan 构建放慢了执行，单 worker 轮里几乎每次都会出现。

## 影响

一个生产者、多个消费者（其中一些会被取消）的通道上，其余消费者看到的顺序不再是发送顺序。依赖顺序的消费者会读到过期数据，例如把“当前状态”按顺序写入通道、由一个长期订阅者读取时，旧状态会出现在新状态之后。带超时或取消的 `channelSelect` 接收方越多，越容易出现。

## 根因方向

`lang/c/vm/core/sync/channel.cc` 的 `ChannelRequeueOrphanValue` 把值追加到缓冲区末尾。

过程如下：

1. 接收协程停靠在 `channelSelect` 上，在通道的 `recvWaiters` 里登记了一个表项。
2. 生产者 `send` 时优先直接交给停靠的接收者，值落到这个表项上（`consumed` 置位，`hasValue` 置位），接收协程被唤醒，但还没有恢复执行。
3. 接收协程在恢复之前被取消。取消路径执行 `ChannelSelectDeregisterAll`，表项上已有值，于是调用 `ChannelRequeueOrphanValue` 把值放回通道。
4. 这段时间里生产者继续发送，后来的值已经在缓冲区中。被放回的值追加在它们之后，所以比它晚发送的值先被收到。

被放回的值比缓冲区里的所有值都早：直接交付只会发生在存在未消费的停靠接收者的时候，而接收者只在缓冲区为空时停靠。它也比所有停靠的发送者早。所以它应当排在缓冲区最前面，或者排在停靠发送者队列的最前面。

修复时要注意同时有多个值被放回的情况：几个接收协程各有一个已送达的值，取消顺序不一定是值送达的顺序，所以不能一律插到最前面，否则它们之间的顺序会反过来。通道需要记住每个被放回的值的送达先后，例如给通道加一个送达计数，被放回的值单独排队并按计数排序，接收时先取这个队列再取缓冲区。读取缓冲区的位置都要跟着改：`recv` 与 `tryRecv`、`channelSelect` 的就绪扫描和 `performRecv`、`len`、GC 根遍历（`lang/c/vm/gc_root_walk.h`）以及 `lang/c/vm/core/ops/attr.cc` 中读取缓冲区长度的属性。

另一个需要确定的地方是契约本身。`lang/c/vm/channel_notes.h` 和 `tests/coroutine/test_co_channel_select_irrevocable_requeue.al` 规定已送达的值必须保持可接收，代码也这样实现。`test_gc_slab_cache_walk_select_cancel.al` 的注释则认为这种值随协程一起丢弃（“至多一次”）。两种说法只能保留一种，建议以 `channel_notes.h` 为准，并改写该测试的注释。

## 复现

用 ASan 构建，在 `<checkout>` 下运行：

```sh
AL_CO_MN=0 AL_GC_THRESHOLD=1 AL_CO_SCHED_STRESS=on \
  <checkout>/output/bin/al <checkout>/tests/gc/test_gc_slab_cache_walk_select_cancel.al
```

多运行几次。失败时退出码为 1，输出里有上面那条断言信息。套件里的对应位置是 `bash tests/run.sh --only gc` 的单 worker 轮。
