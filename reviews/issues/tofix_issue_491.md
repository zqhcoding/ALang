# tofix_issue_491 — exit handler 窗口内主协程帧被自身收尾提前释放

- **对应缺陷单**: `reviews/issues/issue_491_asan_exit_handler_frame_uaf_20261216.md`
- **状态**: 2026-12-18 开发方修复，待审计方验收

## 根因

`exit(0)`（或未捕获 fault）以 SystemExit 打断主协程当前 slice，主协程 slice 收尾走 FinishCoro，
queuePinned 的 readyQueue 所有权是主帧最后一个引用计数单位，主帧随即释放。SystemExit 之后才展开到
`VM::Run()` 的 catch 块并驱动 RunExitHandlers；handler 第一个 slice 的模块变量同步经 mainCoro_
解析 partner，读取已释放帧的 state 原子量（`lang/c/vm/core/coro/slice.cc` partner 配对段）→
ASan use-after-poison，release 形态为 handler 截断。

票据最初的假设（handler 自帧存在第四条提前释放路径）实测不成立：COROTRACE 显示 rc 1→0 的释放
来自主协程自己的 slice teardown，释放对象是主帧。定位期间在 RunCoroSlice 起始处对
`mainCoro_` 与 handler 帧分别打点比对，确认崩溃读取的指针等于主帧地址。

## 修复内容

exit-handler 窗口锚，安装在退出边界：

- `VM::FinishCoro`（`lang/c/vm/core/mn/scheduler.cc`）：完成帧是主帧（`hf == mainCoro_`）时，在
  消费 queuePinned 所有权单位的 GcUnref 之前安装一个 `GcRef` 锚引用，并置
  `exitHandlerAnchorHeld_` 标志（`lang/c/vm/vm.h` 成员）。最后常规单位被消费后主帧保持 rc=1。
- `VM::Run`（`lang/c/vm/core/ops/call.cc`）：四个 catch 路径与正常路径各自在 RunExitHandlers
  完成后经 `VM::ReleaseExitHandlerAnchor(mainCoro)` 释放锚（标志未置位时 no-op，OOM 等
  主协程未完成即 unwind 的路径不产生引用失衡）；正常路径锚释放紧跟 `mainCoro_ = nullptr`。
- 锚窗口 = 主协程收尾到 RunExitHandlers 结束，不覆盖整个脚本执行期。初版把锚装在 Run() 起点，
  主帧全程多出 1 个账本不可枚举的单位，rcAudit 严格账本（`tests/gc/test_gc_module_rc_audit.al`
  零未枚举断言）稳定红；收窄到 FinishCoro 边界后审计不可见，严格账本合约保持无例外。

附带缺陷（异常退出路径从不置空 `mainCoro_`）被锚窗口一并覆盖：锚释放前帧始终有效。

## 观察到的相邻约束（未立案）

在 exit handler 内 `co` 派生协程会 SIGSEGV：MnShutdownWorkers(false) 在 handler 窗口之前拆毁
worker 调度器，spawn 的 MnPromote 随后锁已删除的调度器互斥量。这是调度器先于 handler 拆毁的
设计时序使然，与本单的帧生命周期缺陷无关；守卫注释已声明该形态不在覆盖范围，未另立票据。

## 验证记录

- 修复前 RED 证据：原 repro `tests/io/test_exit_parked_fifo_exit_handler.al` 在 ASan 构建下的
  use-after-poison backtrace（RunCoroSlice ← RunExitHandlers ← Run，读 site 为模块变量同步的
  partner 解析），崩溃日志见对应缺陷单。
- 修复后 ASan 构建：原 repro exit=0 且输出 `exit-handler-ran`；
  `tests/basic/test_exit_handler_module_vars.al` 通过。
- 新守卫 `tests/io/test_exit_handler_frame_window.al`：自子进程两种退出形态（exit(0) 与未捕获
  下标越界）触发 handler，断言 handler 读回模块变量并完整执行
  （`exit-frame-ok _flag=true _count=1`）；ASan 构建下三模式轮全绿。
- rcAudit 严格账本守卫六轮全绿（初版全脚本锚使其稳定红，收窄后归零）。
- ASan 聚焦回归 `bash tests/run.sh --only io,basic` 全绿；Release 最终形态聚焦回归
  `bash tests/run.sh --only gc,coroutine,io,basic,jit --with-suites` 全绿（7 轮
  466+455+432+190+89×3，mem_suite 30/30，无跨轮不一致）。
