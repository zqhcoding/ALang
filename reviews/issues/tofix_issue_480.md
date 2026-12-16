# 480 — 套接字关闭、超时与协程唤醒路径上的数据竞争

状态为 tofix。开发方完成修复，待审计方按发现单验收（`reviews/issues/issue_480_socket_close_wake_races_20261213.md`）。

## 根因

三处竞争，两类根因：

1. 原生停靠登记项：`ApiCoroBlockWithAbandon` / `ApiCoroBlockWithCleanup` 先写字段、再以 relaxed 存储发布登记项指针。协程此前停靠过就已在 `nativeParkedCoros_` 链表里，唤醒方（`WakeCorosParkedOn`）持锁扫描时不经过任何与本次发布相关的锁，relaxed 读取与字段写入之间没有 happens-before 边。协程 stdout 停靠（`stdio.cc`）同形。
2. `SocketContext` 的状态字段（`cancelled`、`firstErrcode`、`recvArmed`、`resultStatus`、`op`、`timerHandle`、`langCoro`、`handle`、`resultStr` 等）是普通类型，事件循环回调（超时、读事件）、worker 上的接收/关闭、后台连接线程三方不加同步读写。

## 修复

1. 发布侧改为 release 存储（`module_api.cc` 两处、`stdio.cc` stdout 停靠），全部解引用登记项字段的读取侧改为 acquire 读取（`park.cc` 的 `SnapshotNativeWaitContext`、`WakeCorosParkedOn` 扫描、`ConsumeAbandonedNativePark`，`stdio.cc` 的三处 drain 扫描）。扫描器读到指针即与发布方建立同步，字段可见。
2. `modules/socket/socket_context.h`：跨线程字段全部改为 `std::atomic`（handle/langCoro/langApi/resultInt/resultStr/connectError/firstErrcode/resultStatus/op/timerHandle/cancelled/recvArmed/pendingCount/recvMax），配套 `SocketCtxFd` 读取辅助；分配从 calloc + placement-new 改为带完整成员初始化的 `new`/`delete`。`socket_raw` 的异步连接取消标志从 `volatile int *` 改为 `std::atomic<int>`。锁不是本次方案（字段更新按唤醒边的既有次序成对，原子化即闭合报告）；pendingFds 数组随 #453 的 accept 路径处理。

## 验收

验收已由开发方在 macOS arm64 TSan 构建（本地门补丁）完成：`test_co_socket_close_dispatch_race.al` 10/10、
`test_co_socket_close_wake_race.al` 10/10，全部无 ThreadSanitizer 报告且退出码 0；ASan 构建同两用例
通过（socket 上下文原子化后无内存报告）。Linux x86_64 TSan 复验与 `--only socket,coroutine` 套件轮由审计方执行。
