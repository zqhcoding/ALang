# 476 — channelSelect 被取消后已送达的值排到缓冲区末尾，先进先出被破坏

状态为 tofix。开发方完成修复，待审计方按发现单验收（`reviews/issues/issue_476_select_cancel_requeue_fifo_20261213.md`）。

## 根因

`ChannelRequeueOrphanValue` 把已送达但接收协程在恢复前被取消的值追加到缓冲区末尾（缓冲满时追加为合成的无帧发送者条目）。该值比缓冲区里所有值都早（直接交付只发生在存在停靠接收者时，而接收者只在缓冲区为空时停靠），所以后发送的值先被收到。多个值被放回时取消顺序也不等于送达顺序。

## 修复

1. `ChannelData` 增加按送达先后的孤儿队列与单调送达计数：两处直接交付点（`send` 会合、select 的 send case）给接收等待项盖序号。
2. `ChannelRequeueOrphanValue` 按序号有序插入孤儿队列；若存在未消费的停靠接收者（它先于任何孤儿停靠），按序号把最老的值直接交付给它。删除合成的无帧发送者分支。
3. 接收路径先取孤儿队列再取缓冲区：`recv`/`tryRecv`、select 的 `performRecv` 与就绪扫描。孤儿弹出不需要缓冲区回填（不占容量）。
4. `len` 与 `ch.len` 属性计入孤儿队列（值为立即可收；取消重排可短暂超过 cap）。GC 根遍历覆盖孤儿队列。
5. 契约按 `channel_notes.h` 定：孤儿值在 `close()` 之后仍可接收（与缓冲区一致）。`channel_notes.h` 不变量、SPEC 中英文 §14.12 select 段、`tests/gc/test_gc_slab_cache_walk_select_cancel.al` 的取消语义注释（正文与实现相反，改为与契约一致，断言不变）同步。
6. 新增守卫 `tests/coroutine/test_co_channel_select_orphan_order.al`：反向取消顺序、孤儿与缓冲混合、孤儿交付给下一个接收者、len/tryRecv、close 后可收、GC 压力下载荷存活。

## 验收

ASan 构建单 worker 压力环境（`AL_CO_MN=0 AL_GC_THRESHOLD=1 AL_CO_SCHED_STRESS=on`）下原复现用例连续 12 次通过；`bash tests/run.sh --only coroutine,gc` 通过。

2026-12-16 开发方复验补充：ASan 构建下守卫 `test_co_channel_select_orphan_order.al` 连续 3 轮通过；ASan 单 worker 压力下审计方守卫 `test_gc_slab_cache_walk_select_cancel.al` 跑 census 压力 11 次均无 FIFO 违例（0/11），其中 2 次命中该守卫自身的取消窗口时序断言（守卫第 76 行，重跑即过，属审计侧守卫的时序窗口而非 FIFO 语义）。macOS Release 全量门三轮守卫均通过；Windows 全量门 r1/r2 守卫通过。

## 2026-12-19 重新送验

2026-12-19 审计方验收退回的阻塞面（孤儿值派发给普通停靠 recv 后被取消即销毁，`issue_525_orphan_plain_recv_cancel_loss_20261219.md`）已修复：`ChannelDetachParked` 的 recv 分支取消时按送达序号把值回填孤儿队列，不再销毁。修复记录见 `reviews/issues/tofix_issue_525.md`。本单待随 #525 一并由审计方重新验收。

## 审计方验收记录（2026-12-30）

守卫 `tests/coroutine/test_co_channel_select_orphan_order.al`、`tests/gc/test_gc_slab_cache_walk_select_cancel.al`在四种调度模式下通过，ASan 下通过。
