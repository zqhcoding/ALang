# tofix_issue_545 — 持容器锁的线程不再进入 GC 屏障（#545）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **此前状态记录**: tofix（2026-12-30 审计方验收不通过，维持 tofix）
- **原状态记录**: tofix（2026-12-21 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_545_container_observer_safepoint_deadlock_20261221.md`

## 根因

与发现单的分析一致。读观察器和写观察器的回调在持有 `containerMutex_` 的状态下被同步调起，
回调的嵌套派发循环在节拍检查点调用 `MnEnterSafepointIfRequested`。这个函数只对 GcGuard
保护区域延迟到达，不检查容器锁，于是回调线程带着锁停在屏障里。收集器遍历容器时也要获取
同一把锁（`ForEachGcChild`），所以持锁停在屏障里的线程会卡住它所等待的回收轮次；法定人数
未满时，其余执行者阻塞在锁上，到不了屏障。

## 修复内容（发现单的修复方向 2）

`MnEnterSafepointIfRequested` 对持有容器锁的线程（`lockLedger_` 非空）采用与 GcGuard 保护
区域相同的处理：

- 回收请求处于挂起状态时不进入屏障，直接返回。线程在锁释放后的下一个检查点到达。挂起的
  轮次没有这个线程就无法开始，因此延迟是安全的。
- 轮次正在进行时，线程在 `collecting_` 条件上等待；等待期间放弃本线程对容器锁的全部持有，
  等待结束后重新获取，保证等待中的线程不占着收集器需要的锁。

延迟的时间有界：持锁线程不停留，继续执行回调。回调内阻塞本来就被运行时禁止，在嵌套原生
调用里让出协程会抛出 `RuntimeError: cannot yield coroutine inside a nested native call`，
因此持锁时长由回调自身的运行时间决定。

## 第二个根因：停摆以外的崩溃

发现单记录读观察器变体出现过一次 SIGSEGV，没有单独分析。屏障死锁消除后，复现用例在
release 构建下 10 次运行中仍有 2 次崩溃（退出码 139，或 malloc 报
`pointer being freed was not allocated`，调用栈经过 `PropagateObserversToChild`）。ASan 构建
给出第一现场：

```
heap-use-after-free, READ of size 8
  使用方（线程 T6）: VM::RunCoroSlice -> std::unordered_map<uint64_t, unsigned int> 的插入
  释放方（线程 T5）: VM::SetContainerTracked -> VM::EvictJitTracesForDebug
                      -> 清空 VMExec 的 hotCounters_ / jitTraceFitness_ / jitTraceCache_
```

`SetContainerTracked(on)` 在每次把容器标记为被跟踪时调用 `EvictJitTracesForDebug()`。这个
函数遍历全部已注册的执行者，直接清空它们的 JIT 缓存，而这些容器只能由所属线程访问。
`PropagateObserversToChild` 对每个新写入被跟踪容器的新子对象都会走到这里，于是多个工作
线程互相清空对方的哈希表。该函数原本只服务于调试器附加，那时执行者都已停止。

修复：

- 驱逐改为按纪元进行。`VM::jitEvictEpoch_` 记录驱逐请求的次数。`EvictJitTracesForDebug()`
  只递增纪元并清空调用线程自己的缓存。每个执行者在进入已缓存的编译跟踪之前调用
  `JitSyncEviction()`，发现自己的 `jitEvictEpochSeen_` 落后时，在自己的线程上清空自己的
  缓存。被驱逐的跟踪不会再被执行，也没有线程触碰其他执行者的缓存。
- `SetContainerTracked(on)` 只在容器从未跟踪变为被跟踪时发出驱逐请求。

## 守卫

- 发现单的复现用例 `tests/dict/test_safepoint_deadlock_observer_callback.al`（审计方用例，
  未改动）。
- 新增 `tests/dict/test_dict_observer_gc_barrier.al`。三个阶段依次只挂写观察器、只挂读观察器、
  两者都挂；每个阶段 8 个协程各做 3000 次读写，main 在此期间显式发起 4 次 `gc.collect()`。
  断言每个协程完成并返回校验和。

## 验证记录（macOS arm64，2026-12-21）

- 守卫的对照：关闭屏障处的持锁推迟后，`test_dict_observer_gc_barrier.al` 运行 33 秒被看门狗
  中止，原因行是 `GC safepoint barrier straggler: quorum 3/10 reached, no collect in flight`；
  恢复之后连续 5 次通过。
- ASan 构建：复现用例 10 次运行全部输出 `DONE`，退出码 0，没有 ASan 报告。
- release 构建：只修复屏障时复现用例 10 次运行中 8 次通过、2 次崩溃；两个修复都包含后
  连续 5 次通过。
- release 构建上的回归标准：复现用例 5 次运行，不挂观察器、只挂写观察器、只挂读观察器三个
  变体各 5 次运行，全部输出 `DONE` 并以退出码 0 结束。
- 聚焦套件 `bash tests/run.sh --only coroutine,dict --spec --fresh`：四轮中 dict 类目全部通过（默认、单执行器、
强制并行三轮各含守卫 `test_dict_observer_gc_barrier.al`），SPEC 套件 456 项全部通过。

## 审计方验收记录（2026-12-30）

macOS 上两条守卫在四种调度模式下通过；Linux 构建主机上默认模式通过；Windows 构建主机上默认与强制并行模式通过，但 stress 调度模式下 `tests/dict/test_safepoint_deadlock_observer_callback.al` 在 7 分钟内没有结束，Windows 聚焦套件也停在同一个用例上。stress 模式的 Windows 面没有通过，维持 tofix。

## 开发方处置记录（2026-12-31）

审计方在 Windows 构建主机的 stress 调度模式下运行 `tests/dict/test_safepoint_deadlock_observer_callback.al`，7 分钟内没有结束。
开发方在同一主机的当前树 `c6ce987e0`（release 构建）上直跑同一用例：

- 默认调度：`DONE all 16 coroutines finished`，退出码 0，用时 6 秒。
- stress 调度（`AL_CO_SCHED_STRESS=on`、`AL_CO_MN=2`）：两次运行均输出 `DONE all 16 coroutines finished`，退出码 0，
  每次用时 7 秒。

审计方观察到的停摆在当前树上没有再现。stress 轮的类目范围是 `coroutine eventloop socket http time native_module`，
不含 `dict`，套件不会在 stress 模式下运行该用例；开发方没有改动代码，提交审计方在当前树上复验。

## 审计方验收记录（2027-01-02）

Windows x64 构建主机直接以压力调度环境（`AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_MARK_VERIFY=1`）运行
`tests/dict/test_safepoint_deadlock_observer_callback.al` 三次，每次 13 秒完成、退出码 0，输出 `DONE all 16 coroutines finished`。
Linux x86_64 ThreadSanitizer 构建（树 `4a01c033`）上 `tests/dict/test_dict_observer_gc_barrier.al` 三次运行退出码 0、没有数据竞争
报告。两个守卫在三平台套件运行的每一轮通过。
