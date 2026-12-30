# Issue #522: [vm/exit·高] exit handler 窗口内 spawn 协程走已拆除的调度器 → SIGSEGV

- 类别：VM 退出路径
- 风险：高（注册了会 spawn 的 exit handler 的程序在退出时崩溃）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-19 开发方修复完成，待审计方验收；修复记录见 `reviews/issues/tofix_issue_522.md`）

## 现象（实测，macOS arm64 release，rc=139）

```al
registerExitHandler(function() {
    h = co ChildWork()
    r = h.wait(2000)
    print("handler got: " + str(r))
})
function ChildWork() { return 1 }
exit(0)
```

SIGSEGV，回溯：`RunExitHandlers → RunCoroUntilDone → RunCoroSlice → InstCo → SpawnCoroFromStack → MnPromote → mutex::lock`，fault addr 0x0——`sched_` 已在 `MnShutdownWorkers` 中 delete 置空（scheduler.cc:475-476），handler 窗口的 MnPromote 解引用空指针。既有守卫 `tests/io/test_exit_handler_frame_window.al` 头注释明确把它列为"独立于帧生命周期的另一问题"，但树内无缺陷单跟踪。

## 复现测试用例

`tests/io/test_exit_handler_spawn_scheduler.al`（守卫已写入仓库，当前 RED：自子进程断言 `handler-joined 1` 未出现 + SIGSEGV）。

## SPEC 引用

§18.1/§20（exit handler 契约：handler 在退出边界完整运行；未规定 handler 内 spawn 的行为——需补一段：要么支持，要么引导性拒绝）。

## 源码证据

`lang/c/vm/core/mn/scheduler.cc:475-476`（MnShutdownWorkers 删除 sched_）；`lang/c/vm/vm.cc:952-1088`（RunExitHandlers 在拆除之后运行）；`lang/c/vm/core/ops/call.cc` 四个异常退出路径的锚释放都在 join 之后，唯独正常路径在 join 前（`ReleaseExitHandlerAnchor` 于 5010-5011、join 于 5033）——a262fbeae 修复未覆盖的兄弟分支。

## 影响

下游清理逻辑（flush 队列、通知汇总）常在 exit handler 里做异步收尾；当前形态直接崩溃。

## 修复方向

方案 A：handler 窗口内 `co` 与 `wait` 引导性拒绝（RuntimeError，提示在 handler 外完成异步收尾）；方案 B：handler 窗口重建最小调度器或改为主协程内联驱动（不依赖 sched_）。同时把正常退出路径的锚释移到 join 之后，与异常路径对齐。
