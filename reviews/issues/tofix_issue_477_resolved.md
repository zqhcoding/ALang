# 477 — 退出收尾时主线程改写执行状态，worker 仍在协程切片中读取

状态为 tofix。开发方完成修复，待审计方按发现单验收（`reviews/issues/issue_477_exit_worker_state_race_20261213.md`）。

## 根因

被竞争的两个字段都是 VM 成员（VM 对象是 main 的栈局部，所以 TSan 报告"Location is stack of main thread"）：

- `sysmonActive_`（1 字节）：`VM::Run` 的正常完成、SystemExit、错误和 panic 各退出路径都在 `MnShutdownWorkers` 的 join 之前把它写为 false（drain 模式下 join 要等队列排空，窗口很长），而 worker 在每个切片开头读它决定是否调用 `sysmon_.NoteProgress()`。
- `mainCoro_`（8 字节）：`RunCoroUntilDone` 返回后主协程已被释放，`VM::Run` 立即把它清空（防止 sync-partner 路径看到悬垂帧），而 drain 模式的 worker 在切片开头和 `SyncModuleRootFromAttrs` 里仍在读它。

两处读写都不是原子操作，也没有任何锁或次序屏障覆盖。

## 修复

两个字段改为原子成员（默认顺序）：`lang/c/vm/vm.h` 中 `mainCoro_` 改为 `std::atomic<HeapFrame *>`，`sysmonActive_` 改为 `std::atomic<bool>`。全部读写点（`call.cc`、`scheduler.cc`、`slice.cc`、`drive.cc`、`generator.cc`、`vm.cc`）通过隐式转换保持原语法，无调用点改动。同步修正了两处过期注释（`sysmonActive_` "set once and never changes" 的描述，以及 `mainCoro_` 缺少的原子性说明）。

## 验收

验收已由开发方在 macOS arm64 TSan 构建（本地门补丁）完成：`test_co_exit_during_churn.al` 10/10、
压力环境 `test_co_mn_gc_result_waiters.al` 10/10、`test_co_mn_exit_with_busy_coro.al` 10/10，
全部无 ThreadSanitizer 报告且退出码 0。`--only coroutine` 的套件轮与 Linux x86_64 TSan 复验由审计方执行。
