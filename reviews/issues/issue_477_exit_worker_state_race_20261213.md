# Issue 477: [语言运行时/中] 退出收尾时主线程改写执行状态，worker 线程仍在协程切片中读取

- **分类**: 语言运行时（M:N 调度 / 退出路径）
- **风险**: 中。目前只在 ThreadSanitizer 构建下表现为数据竞争报告，release 构建下没有观察到崩溃。被竞争的是主线程栈上的一个状态字节，主线程在 worker 线程退出切片循环之前就改写它；如果 worker 据此决定是否继续访问主线程的执行状态，退出路径上可能出现释放后访问。
- **日期**: 2026-12-13
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_477_resolved.md`）。原状态记录：open

## 现象（实测）

ThreadSanitizer 构建，运行 `tests/coroutine/test_co_exit_during_churn.al`，3 次中 2 次在输出 `EXIT-OK` 之后报告数据竞争，并以 SIGABRT 结束（退出码 139）。报告的要点如下：

```
Write of size 1 by main thread:
    #0 lang::vm::VM::Run(...)
    #1 main

Previous read of size 1 by thread T8:
    #0 lang::vm::VM::RunCoroSlice(lang::vm::HeapFrame*, int)
    #1 lang::vm::VM::RunCoroSlice(lang::vm::HeapFrame*, int)
    #2 lang::vm::VM::MnWorkerTrampoline(void*)

Location is stack of main thread.
```

该测试启动两个不停分配的协程，主协程在 50 毫秒后调用 `exit(0)`。文件头的说明写明了预期的顺序：退出时先停下并等待 worker 线程结束，再释放堆。报告说明至少有一个 worker 在主线程进入 `VM::Run` 的收尾代码时还在执行协程切片。

主协程正常结束时也有同样的报告。ThreadSanitizer 构建加压力调度环境（`AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_MARK_VERIFY=1`）运行 `tests/coroutine/test_co_mn_gc_result_waiters.al`，测试自身通过，随后报告的竞争有三种形状，都是主线程在 `VM::Run` 中改写主线程栈上的状态，worker 线程同时在读取：

- 读取方在 `RunCoroSlice` 中，读取 1 个字节，与上面的报告相同。
- 读取方在 `RunCoroSlice` 中，读取 8 个字节。
- 读取方在 `SyncModuleRootFromAttrs` 中，读取 8 个字节。

这个问题早于当前工作树的改动。修复之前的代码上，`test_co_exit_during_churn` 3 次中 2 次出现相同的报告，`test_co_mn_gc_result_waiters` 3 次中 2 次出现后两种形状。

## 影响

`exit()` 在协程仍在运行时被调用就会进入这条路径，长期运行的服务和带后台任务的脚本都可能遇到。目前的后果是退出阶段的数据竞争；worker 若在收尾之后继续访问主线程的执行状态，会读到已经失效的数据。

## 根因方向

被改写的是主线程栈上的执行状态，至少涉及一个 1 字节字段和一个 8 字节字段，具体是哪些字段还没有定位，因为发布构建的链接结果不带行号信息。修复前先用带调试信息的构建重跑一次，确定这些字段是什么、worker 在切片的哪个位置读取它们。之后有两条路：把这些字段的读写改成原子操作；或者在改写之前先让全部 worker 线程离开切片循环并等待它们结束。`test_co_exit_during_churn` 的文件头说明要求的是后一种顺序。

## 复现

用 ThreadSanitizer 构建（`bash build.sh -T`），在 `<checkout>` 下运行，多运行几次：

```sh
<checkout>/output/bin/al <checkout>/tests/coroutine/test_co_exit_during_churn.al
AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_MARK_VERIFY=1 \
  <checkout>/output/bin/al <checkout>/tests/coroutine/test_co_mn_gc_result_waiters.al
```

出现报告时退出码为 139，标准错误里有 `WARNING: ThreadSanitizer: data race`，两边调用栈如上。
