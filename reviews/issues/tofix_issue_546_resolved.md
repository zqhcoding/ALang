# tofix_issue_546 — JIT 驱逐不再跨线程清空执行者缓存（#546）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-21 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_546_jit_eviction_cross_thread_clear_20261221.md`

## 根因

见发现单。`EvictJitTracesForDebug()` 从调用线程直接清空所有已注册执行者的 JIT 缓存，而这些
缓存只能由所属线程访问。容器每次从未跟踪变为被跟踪都会触发这个调用。

## 修复内容

- 新增全局纪元计数 `VM::jitEvictEpoch_`。`EvictJitTracesForDebug()` 只递增纪元，并调用
  `EvictJitTracesOnExec` 清空调用线程自己的缓存。原函数中遍历 `RegisteredExecs()` 的循环已删除。
- 每个执行者记录 `jitEvictEpochSeen_`。进入已缓存的编译跟踪之前调用 `VM::JitSyncEviction()`：
  纪元落后时先在自己的线程上清空自己的缓存。两个跟踪入口（`RunCoroSlice` 的内联回边和
  `InstJump`）都已覆盖，被驱逐的跟踪不会再被执行。回边上的热计数路径没有增加开销。
- `SetContainerTracked(h, true)` 只在容器从未跟踪变为被跟踪时发出驱逐请求。
- 调试器附加路径沿用同一个函数：各执行者在下一次进入编译跟踪之前完成驱逐，效果与原先的
  立即清空相同。

## 守卫

`tests/dict/test_dict_observer_gc_barrier.al` 与发现单 #545 的复现用例
`tests/dict/test_safepoint_deadlock_observer_callback.al`。

## 验证记录（macOS arm64，2026-12-21）

- ASan 构建：复现用例修复前 3 次运行中 2 次报告 heap-use-after-free；修复后 10 次运行全部
  输出 `DONE`，退出码 0，没有 ASan 报告。不挂观察器、只挂写观察器、只挂读观察器三个变体
  各 5 次运行同样全部通过。
- release 构建：复现用例修复前 5 次运行中 2 次崩溃；修复后连续 5 次通过。

## 审计方验收记录（2026-12-30）

守卫 `tests/dict/test_dict_observer_gc_barrier.al` 与复现用例 `tests/dict/test_safepoint_deadlock_observer_callback.al`在 JIT 开启与 `-j=disable` 两种模式下通过，ASan 下通过。
