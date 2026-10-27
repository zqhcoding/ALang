# tofix_issue_208 — coroNativeContext 对的双锁不配对竞态：重放读者解引用移入注册表锁（红方处置）

- **状态**: tofix（落树待验收；Linux TSan 判据待实机会话补录）
- **处置日期**: 2026-10-26

## 根因（采纳蓝军定位）

`(coroNativeContextWrapped, coroNativeContext)` 对与 `CoroNativeContextEntry`
生命周期的写/释放端（`CoroUnblock` 的 unwrap+delete，park.cc 两处）运行在
`parkedCorosMutex_`（M0）下；切片尾 teardown 的 staged-wake 重放读者
（slice.cc）在 `earlyWakeMutex_`（M1）下读同一对字段并对 `entry->ctx` 解引用
——两把不同的锁护卫同一生命周期，违反 CoroUnblock 注释明言的「读对与解引用
必须在同一把锁下」契约。worker 侧对已 delete 的 entry 解引用 = UAF 读窗
（TSan 2 条同形 data race 实证，Linux x86_64 首捕）。

## 修复

新增 `VM::SnapshotNativeWaitContext(HeapFrame *)`（park.cc）：在
`parkedCorosMutex_` 下做 (wrapped, entry->ctx) 的一致性快照——与 unwrap+delete
同一把锁。两个读者改用该快照：

1. **slice.cc 重放读者**（本单主体）：在既有 `earlyWakeMutex_` 临界区内嵌套
   调用快照（锁序 M1 → M0，与 park.cc staging 注释的文档化锁序一致——
   「parkedCorosMutex_ nests inside earlyWakeMutex_; the inverse order never
   occurs」，无逆序路径：持 M0 的 CoroUnblock/WakeCorosParkedOn/
   ConsumeAbandonedNativePark 均不获取 M1）；
2. **park.cc CoroUnblock 自身的 pending 读取**（无锁裸读，同族 UAF 面）：两个
   并发 waker 竞争时，输家在 CAS 前的 `entry->ctx` 解引用可与赢家的 delete 竞
   窗——同样收进注册表锁。

stdio.cc 的四处解引用为事件环单线程语境（drain 回调自身即 waker，无跨线程
delete 端），不在本单范围。

## 验证

- macOS arm64 release：test_co_mn_chaos / test_co_park_registry_dedup /
  test_co_wait_chain_native_stack 默认 + stress 双模式 rc=0；
  coroutine 聚焦套件 167/167 × 3 轮（main/single-worker/stress）全绿。
- **Linux TSan 判据（单内验收标准）**：TSan 全量插桩 mn_chaos ×3 +
  park_registry_dedup ×3 + wait_chain ×3 全 0 race、test_co_mn_chaos rc=0——
  待 Linux 实机会话执行后在本节补录。
- 锁序论证：M1 → M0 嵌套与既有文档化次序一致；快照内无其它锁获取（M0 保持
  叶锁约定）。

## 问题单

`reviews/issues/issue_208_coro_ctx_dual_lock_race_20261025.md`。
