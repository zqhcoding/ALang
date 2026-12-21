# Issue #491: [VM/中] ASan 构建下 exit handler 窗口内主协程帧释放后使用

- **分类**: VM（进程退出路径；主协程帧生命周期）。
- **风险**: 中。仅 ASan（Debug+sanitizer）构建必现，release 构建未观察到崩溃；存在静默内存破坏的
  可能。退出路径（exit handler + 停泊协程）是每个进程都会走的面。
- **日期**: 2026-12-16（2026-12-18 开发方定位并修复，纠正本单最初的根因方向）
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_491_resolved.md`）。原状态记录：tofix（开发方已修复，待审计方验收；根因与修复记录见
  `reviews/issues/tofix_issue_491.md`）

## 现象（实测）

macOS arm64、`bash build.sh -A` 构建。`tests/io/test_exit_parked_fifo_exit_handler.al`：
`co ParkedReader()` 停泊在无写者的 FIFO 上，`exit(0)` 触发 RunExitHandlers 运行 OnExit。handler 的
第一个 slice 起始处读取已释放的主协程帧：

```
ERROR: AddressSanitizer: use-after-poison on address 0x...030
READ of size 4
    #0 __cxx_atomic_load<lang::vm::CoroState>
    #3 lang::vm::VM::RunCoroSlice(lang::vm::HeapFrame*, int)+0x34b4
    #6 lang::vm::VM::RunExitHandlers()+0x19e4
    #7 lang::vm::VM::Run(...)
[ASANDEATH] free node=0x...010 path=rc frame=native
```

同一测试在同一次会话里：`tests/basic/test_exit_handler_module_vars.al` 在 ASan 构建下输出缺失
（handler 执行中断），release 构建下两者均通过。

## 根因（实测确认，纠正本单最初的"handler 帧第四条释放路径"假设）

被释放的帧是**主协程帧 mainCoro_**，不是 handler 自己的帧。完整链条：

1. `exit(0)`（或未捕获 fault）以 SystemExit 打断主协程的当前 slice；主协程 slice 收尾走
   FinishCoro，queuePinned 的 readyQueue 所有权是主帧最后一个引用计数单位，rc 1→0，主帧在此被
   释放（COROTRACE 实测 `rcBefore=1` 的释放发生在主协程自己的 slice teardown 内）。
2. SystemExit 异常继续向上展开到 `VM::Run()` 的 catch 块，随后才调 RunExitHandlers 驱动 handler。
3. handler 的第一个 slice 起始处做模块变量同步，partner 解析路径读取 `mainCoro_->state` 原子量
   （`lang/c/vm/core/coro/slice.cc` 模块变量同步的 partner 配对段），此时 mainCoro_ 仍指向已释放
   的帧 → use-after-poison。ASan 构建的分配/时序差异只是让既有缺陷显形；release 构建的形态是
   handler 执行被截断（`test_exit_handler_module_vars.al` 输出缺失）。

附带缺陷：异常退出路径从不置空 `mainCoro_`（此前只有正常路径 `mainCoro_ = nullptr`），崩溃读取走
的正是这个悬垂指针。

## 复现

```
bash build.sh -A
rm -rf tests/io/.alc
timeout 90 output/bin/al tests/io/test_exit_parked_fifo_exit_handler.al
```

修复前的提交（fe3 前的工作基线，即本会话全部改动之前）在同一 ASan 构建上同样崩溃，故非本会话
引入；release 构建不崩溃。

## 修复（开发方，2026-12-18）

exit-handler 窗口锚，安装在退出边界（`lang/c/vm/core/mn/scheduler.cc` `VM::FinishCoro` +
`lang/c/vm/core/ops/call.cc` `VM::Run`）：

- `FinishCoro` 在主帧完成时、消费 queuePinned 所有权单位的 GcUnref 之前，检测 `hf == mainCoro_`
  并安装一个 `GcRef` 锚引用（置 `exitHandlerAnchorHeld_` 标志，`lang/c/vm/vm.h` 成员）。效果：
  最后常规单位被消费后主帧仍保持 rc=1 存活，直到 handler 窗口结束。
- `VM::Run` 的四个 catch 路径（MemoryError/bad_alloc、SystemExit `exit(code)`、`Exception&`、
  `std::exception`）与正常路径（`mainCoro_ = nullptr` 之后）各自经 `VM::ReleaseExitHandlerAnchor`
  释放锚；标志未置位（主协程未完成即 unwind，如 OOM 路径）时释放为 no-op，不产生引用失衡。
- 锚窗口从主协程收尾起，到 RunExitHandlers 完成止——不覆盖整个脚本执行期。这是有意的收窄：
  初版实现把锚装在 Run() 起点，主帧在整个脚本期间多出一个账本不可枚举的引用单位，rcAudit
  严格账本（零未枚举单位）稳定红；收窄后锚只在主协程完成之后存在，审计全程不可见，严格账本
  合约保持无例外。正常路径的 `mainCoro->result` 悬垂注释同步更新（帧槽位在完成时照旧拆毁，
  result 仍只从返回值取）。

## 验证记录（开发方）

- 修复前 RED 证据：上方 use-after-poison backtrace（原 repro 崩溃日志）。
- 修复后 ASan 构建：`test_exit_parked_fifo_exit_handler.al` exit=0 且输出 `exit-handler-ran`；
  `test_exit_handler_module_vars.al` 通过。
- 新守卫 `tests/io/test_exit_handler_frame_window.al`：自子进程（os.popen）分别以 exit(0) 与
  未捕获下标越界两种退出形态触发 handler，断言 handler 完整执行并读回模块变量
  （`exit-frame-ok _flag=true _count=1`），ASan 构建下守卫全绿。
- rcAudit 严格账本守卫 `tests/gc/test_gc_module_rc_audit.al` 六轮全绿（初版全脚本锚使其稳定红，
  收窄后归零——证明锚没有留下不可枚举的引用单位）。
- ASan 聚焦回归 `bash tests/run.sh --only io,basic` 全绿；两枚新守卫
  （本单守卫 + `tests/gc/test_gc_coscope_module_frame_release.al`）在 ASan 构建下均通过。
- Release 最终形态聚焦回归 `bash tests/run.sh --only gc,coroutine,io,basic,jit --with-suites`
  全绿：7 轮（466+455+432+190+89×3），mem_suite 30/30，无跨轮不一致。

## 影响

- ASan 构建下 exit handler 路径崩溃或静默破坏，掩盖该构建上的其他调试信号。
- release 构建存在同一未定义行为的静默形态（handler 截断）。
