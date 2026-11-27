# Issue #125: [GC/内存安全] parked（挂起）的观察者与 assist 驱动目标不被 mark 追踪：sweep 无视 refcount 释放运行中协程的帧

- **分类**: 协程运行时（GC 根集完整性 / safepoint 屏障覆盖）
- **风险**: **高**（默认并行运行时配合分配压力会触发 UAF（use-after-free，释放后仍被访问）；开发方测试已复现 double-run 级联 abort）
- **日期**: 2026-10-03
- **状态**: resolved（2026-10-10 审计方验收通过（守卫测试在 3 种模式与全量套件下全部通过）；原记录：修复 `36bf54b1`：mark 追踪 resultWaiters、AssistDriveGuard 登记 inFlightDrives_、assist 目标可达性；守卫 test_co_mn_gc_result_waiters / test_co_mn_gc_assist_drive 各跑 3 轮全部通过）

## 现象（macOS arm64 release，AL_GC_THRESHOLD=500）

### A. fire-and-forget（发出去就不管结果）的观察者被 sweep 回收

`co { t.result }`（无句柄观察者）经 `MnParkForResult` park（挂起）后：
- 不在任何调度队列（worker 已弹出）
- 不在 `nativeParkedCoros_`（MnParkForResult 刻意不注册）
- 只被目标的 `resultWaiters` 引用，而 GcMarkRoots 从不追踪这个向量

sweep 无视 refcount 释放未标记对象（gc.cc SweepPhase）：观察者帧先被释放，目标完成时执行
`FinishCoro → CoroUnblock(悬空帧)`，槽位被新协程复用，伪唤醒触发 double-run 守卫，
8 个 worker 同时打出 FATAL 后进程 SIGABRT：

```
FATAL [vm.cc:20510 RunCoroSlice] RunCoroSlice: double-run detected hf=0x77e849e08 id=15 state=1 stack=0 depth=2 ...
[ABORT] why: SIGABRT
```

### B. assist 驱动目标仅存于 C++ 局部变量

worker assist loop 经 `MnPullIfQueued` 拉取目标后逐切片驱动它，这段时间目标帧不在任何队列和注册表里；
safepoint 到达点（vm.cc:22549）正处于目标只被一个 C++ 局部变量持有的时刻，违反 "no GC references held in C++ locals"
契约（vm.cc:7916 注释）。sweep 会释放正在运行的目标，下一次 assist 迭代发生 UAF。开启 stress 后测试红：

```
test_co_mn_gc_assist_drive.al: TimeoutError: wait timed out   （目标被释放，观察者永不醒）
```

### C. 主线程 executor 不在 RegisteredExecs

`sched_->execs` 只由 `MnWorkerLoop` 注册（vm.cc:7771）；当 worker 充当 GC 收集者时，没有谁去追踪主线程 `execDefault_` 的
frameStack_/coroSavedStack_/thrownValue_。主线程可以在嵌套
native 回调（CallFunctionAndReturn → .result → 嵌套泵）期间持有活栈状态时到达 safepoint。

## 根因方向

- `MarkProcessOne` 不 trace `hf->resultWaiters`；GcMarkRoots §1c 的根清单不含主线程 exec，
  也不含各 exec 的 `currentCoro_`
- assist 拉取目标后没有 pin（固定在根集）或重新入队的动作
- 修复（补全追踪）：传递追踪 resultWaiters、注册主线程 exec、assist 目标在驱动期间
  放进受 sched 锁保护的列表加以追踪、给 earlyWakes_ 也加 pin
- 屏障重构（把 pool 线程/native 线程纳入 quorum）另立专门项目

## 复现

```bash
AL_GC_THRESHOLD=500 output/bin/al tests/coroutine/test_co_mn_gc_result_waiters.al   # ABORT
AL_CO_SCHED_STRESS=on AL_GC_THRESHOLD=500 output/bin/al tests/coroutine/test_co_mn_gc_assist_drive.al
```

## 关联

- `test_co_mn_gc_result_waiters.al`（测试红，进程 ABORT）+ `.env`
- `test_co_mn_gc_assist_drive.al`（测试在 stress 下红）+ `.env`
- `test_co_mn_assist_complete_wakes_waiters.al`（assist 完成的记账缺陷见 #126，stress 下测试红）
