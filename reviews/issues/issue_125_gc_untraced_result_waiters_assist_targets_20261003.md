# Issue #125 — [GC/内存安全] parked 观察者与 assist 驱动目标不被 mark 追踪：sweep 无视 refcount 释放运行中帧

- **分类**: 协程运行时（GC 根集完整性 / safepoint 屏障覆盖）
- **风险**: **高**（默认并行运行时 + 分配压力下 UAF；已红测复现 double-run 级联 abort）
- **日期**: 2026-10-03
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×3 模式 + 全量套件绿）；原记录：修复 `36bf54b1`：mark 追踪 resultWaiters、AssistDriveGuard 登记 inFlightDrives_、assist 目标可达性；守护 test_co_mn_gc_result_waiters / test_co_mn_gc_assist_drive ×3 轮绿）

## 现象（macOS arm64 release，AL_GC_THRESHOLD=500）

### A. fire-and-forget 观察者被 sweep

`co { t.result }`（无句柄观察者）经 `MnParkForResult` park 后：
- 不在任何调度队列（worker 已弹出）
- 不在 `nativeParkedCoros_`（MnParkForResult 刻意不注册）
- 仅被目标的 `resultWaiters` 引用——**GcMarkRoots 从不追踪该向量**

sweep 无视 refcount 释放未标记对象（gc.cc SweepPhase）→ 观察者帧被释放 → 目标完成时
`FinishCoro → CoroUnblock(悬空帧)` → 槽位被新协程复用 → 伪唤醒触发 double-run 守卫，
8 个 worker 同时打出 FATAL 后 SIGABRT：

```
FATAL [vm.cc:20510 RunCoroSlice] RunCoroSlice: double-run detected hf=0x77e849e08 id=15 state=1 stack=0 depth=2 ...
[ABORT] why: SIGABRT
```

### B. assist 驱动目标仅存于 C++ 局部变量

worker assist loop `MnPullIfQueued` 拉取目标后逐片重切，帧脱离所有队列与注册表；
safepoint 到达点（vm.cc:22549）跨越该 C++ 局部——违反 "no GC references held in C++ locals"
契约（vm.cc:7916 注释）。sweep 释放运行中目标，下一 assist 迭代 UAF。stress 下红：

```
test_co_mn_gc_assist_drive.al: TimeoutError: wait timed out   （目标被释放，观察者永不醒）
```

### C. 主线程 executor 不在 RegisteredExecs

`sched_->execs` 仅由 `MnWorkerLoop` 注册（vm.cc:7771）；主线程 `execDefault_` 的
frameStack_/coroSavedStack_/thrownValue_ 在 worker 为收集者时无人追踪。主线程可从嵌套
native 回调（CallFunctionAndReturn → .result → 嵌套泵）在持有活栈状态时到达 safepoint。

## 根因方向

- `MarkProcessOne` 不 trace `hf->resultWaiters`；GcMarkRoots §1c 不含主线程 exec、
  不含各 exec 的 `currentCoro_`
- assist 拉取目标无 pin/再入队
- 修复（追踪补全）：resultWaiters 传递追踪 + 主线程 exec 注册 + assist 目标在驱动期间
  经 sched 锁保护列表追踪 + earlyWakes_ 加 pin
- 屏障重构（pool 线程/native 线程纳入 quorum）另立专项

## 复现

```bash
AL_GC_THRESHOLD=500 output/bin/al tests/coroutine/test_co_mn_gc_result_waiters.al   # ABORT
AL_CO_SCHED_STRESS=on AL_GC_THRESHOLD=500 output/bin/al tests/coroutine/test_co_mn_gc_assist_drive.al
```

## 关联

- `test_co_mn_gc_result_waiters.al`（红：ABORT）+ `.env`
- `test_co_mn_gc_assist_drive.al`（红：stress）+ `.env`
- `test_co_mn_assist_complete_wakes_waiters.al`（assist 完成记账缺陷见 #126，stress 红）
