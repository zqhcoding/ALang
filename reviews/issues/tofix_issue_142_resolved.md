# tofix_issue_142: StopEventLoop write(stopPipe) EAGAIN 风暴：停机阶段多线程紧循环写满管道且无退避

- **根因**: `StopEventLoop` 缺少幂等保护：`stopped.store(true)` 之后，每个调用方
  仍会写唤醒字节。停机阶段多个线程（worker/退出协程/模块 adapter 紧循环）在无人
  消费管道的窗口内重复调用：64KB 管道填满（65536 待消费字节）后，每次调用都得到
  EAGAIN 并各打一条 LOG_E。macOS ASan 实测每轮 5-6 万行 ERROR 刷屏，关停期间
  CPU 空转。这不是内存安全问题。Linux eventfd（8 字节定长）与 Windows 路径的
  形态不同，但同样缺少幂等保护。
- **修复**（`19ba79ed`，`lang/c/vm/event_loop.cc`）: 唤醒写以
  `stopped.exchange(true)` 门控，只有 false→true 迁移会执行写。重复调用方
  成为 no-op；`ResetEventLoopStop` 重置后重新武装，下一轮 RunEventLoop
  正常。RunEventLoop 内部的 `stopped=true` 直写保持原语义（本就不经过此门控）。
- **验证**: mem_exception_churn（AL_GC_THRESHOLD=5000）err.txt 实测
  StopEventLoop ERROR 为 0 行（修复前数万行）；聚焦回归
  gc/coroutine/io/http 254/254 重复跑 2 轮 + 196/196；全量验证三轮绿。
- **状态**: resolved（2026-10-08，兼任红蓝，全量验证见 README.md 7.7）
