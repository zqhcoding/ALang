# tofix_issue_208: coroNativeContext 这一对字段的保护锁不配对：重放读者被移进注册表锁里再解引用（开发方处置）

- **状态**: tofix（改动已提交进仓库，等待验收；Linux TSan 判据要等实机会话补录）
- **处置日期**: 2026-10-26

## 根因（采纳审计方定位）

`(coroNativeContextWrapped, coroNativeContext)` 这一对字段，以及 `CoroNativeContextEntry`
生命周期的写入和释放端（`CoroUnblock` 里的 unwrap+delete，park.cc 两处）都在
`parkedCorosMutex_`（M0）下面执行。切片结束时 teardown 的 staged-wake 重放读者
（slice.cc）却在 `earlyWakeMutex_`（M1）下面读同一对字段，并对 `entry->ctx` 解引用。
两把不同的锁保护同一个生命周期，这违反 CoroUnblock 注释里明确写的契约：读这一对字段
和解引用必须在同一把锁下。worker 侧对已经 delete 的 entry 解引用，就构成了一个 UAF
读窗口。TSan 报了 2 条形状相同的数据竞争，在 Linux x86_64 上首次抓到。

## 修复

新增 `VM::SnapshotNativeWaitContext(HeapFrame *)`（park.cc）：在
`parkedCorosMutex_` 下面对 (wrapped, entry->ctx) 做一致性快照，用的就是 unwrap+delete
的那把锁。两个读者都改用这个快照：

1. slice.cc 的重放读者（本单主体）：在原有的 `earlyWakeMutex_` 临界区里嵌套
   调用快照。锁序是 M1 → M0，和 park.cc staging 注释里写明的锁序一致
   （"parkedCorosMutex_ nests inside earlyWakeMutex_; the inverse order never
   occurs"）。不存在逆序路径：持有 M0 的 CoroUnblock/WakeCorosParkedOn/
   ConsumeAbandonedNativePark 都不会去获取 M1；
2. park.cc 里 CoroUnblock 自己的 pending 读取（原来是不加锁的直接读，属于同一种
   UAF 风险）：两个 waker 并发竞争时，失败的一方在 CAS 之前解引用 `entry->ctx`，
   可能和成功一方的 delete 撞上。这一处同样收进注册表锁。

stdio.cc 的四处解引用不在本单范围内：那里是事件环的单线程语境（drain 回调自己就是
waker，没有跨线程的 delete 端）。

## 验证

- macOS arm64 release：test_co_mn_chaos / test_co_park_registry_dedup /
  test_co_wait_chain_native_stack 在默认和 stress 两种模式下 rc=0；
  coroutine 聚焦套件 167/167，三种模式（main/single-worker/stress）各跑 3 轮，全部通过。
- Linux TSan 判据（单内验收标准）：TSan 全量插桩的 mn_chaos 跑 3 轮、
  park_registry_dedup 跑 3 轮、wait_chain 跑 3 轮，结果都是 0 race，并且
  test_co_mn_chaos rc=0。这一项要等 Linux 实机会话跑完之后再回到本节补录。
- 锁序论证：M1 → M0 的嵌套与既有的文档化次序一致；快照内部不再获取其它锁
  （M0 继续保持叶锁的约定）。

## 问题单

`reviews/issues/issue_208_coro_ctx_dual_lock_race_20261025.md`。
