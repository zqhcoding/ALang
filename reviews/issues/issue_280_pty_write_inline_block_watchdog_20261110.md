#280 — [模块/pty·高] pty:write 在 VM 线程内联阻塞排空：子进程不读 stdin 时卡死 VM 线程（watchdog abort），并发 close 复用 fd 号可关到无关 pty

- **分类**: 模块运行时（pty × 双模式契约缺口 + fd 号复用竞态）
- **风险**: 高。在 `co` 中对不读 stdin 的子进程（raw 模式 TUI 最典型）调用 `pty:write`，
  master fd 的输入缓冲写满后，`write()` 在 VM 线程上永久阻塞。心跳随之停滞，看门狗连续
  4 轮 SIGURG 抢占都无法打断这次原生调用，最终 `DumpAndAbort` 终止全进程（rc=134）。
  自然写法（TUI harness 注入按键/滚轮事件）很容易踩中。同文件的
  `pty.read`/`pty.readBytes` 早已双模式化，唯独 write 没有做到
- **日期**: 2026-11-10（freeaccess e2e `tests/e2e/burst.al` 压测复现；crash dump 写入
  `/var/folders/.../alang_crash/`）
- **状态**: fixed（本轮完成：PtyWrite 双模式；TerminateChild/PtyWait 迟到 close 前按
  attr 权威重读；`__writeCtx` 取消登记。SPEC §12.3.11 同步更新；配套固定用例见
  `tests/pty/test_pty_write_no_reader.al`）

## 观测行为（实测，macOS arm64 release，freeaccess burst.al）

```
[CRASH] why: SIGABRT
[ABORT] frame[5] sym _ZN4lang2vm6SysMon12DumpAndAbortEPKcyyy+0x284 (in al)
[ABORT] frame[6] sym _ZN4lang2vm6SysMon10SysmonLoopEv+0x29a4 (in al)
=== VM Thread Native Stack ===
  2   libpty.dylib   _Z8PtyWriteP13LangModuleApiP8LangSloti + 236
  3   al             _ZN4lang2vm2VM14InstCallMethodEl + 13688
```

- watchdog dump：`Reason: VM thread heartbeat stall`，`No VM progress for 32 seconds`；
- 事件环在 18 条 timer 完成记录后停摆，libpty 的 pool-probe 定时器 32s 未触发（VM 线程
  卡死，事件循环停摆）；
- POSIX 下规范的子进程（canonical 模式）缓冲满时丢弃输入、不产生背压，master write 不会
  阻塞。raw 模式要等队列满才会阻塞 master write，这正是 burst 压测中 TUI 子进程（raw
  模式）踩中的形态；
- 内核佐证（最小 C 探针）：SIGTERM 杀掉会话首进程后，后续 master write 立即返回 `EIO`
  （BSD tty hangup；孤儿进程持有 slave fd 也不阻止 hangup）。这也是修复后 kill 能及时
  解除挂起写的原因。

## 源码证据

- `modules/pty/pty_adapter.cc`（修复前）：`PtyWrite` 在 `BeginNativeWait` 包裹下用内联
  `write()` 循环排空，执行器线程被无界阻塞。`PtyRead`/`PtyReadBytes` 已是
  `BlockingWorkQueue::Submit` + `CoroBlockWithCleanup` + `resumeContext` 双模式
  （同文件 319/739 行），只有 write 没有覆盖；
- 看门狗语义：`lang/c/vm/sysmon.cc` heartbeat-stall 检查（POSIX 4 轮 SIGURG 抢占失败后
  `DumpAndAbort`）。SPEC §24.3「线程池等待通过 completion probe 保持泵非静止」——
  `BlockingWorkQueue::Submit` 自动带 probe 计数（`modules/common/blocking_queue.cc:127/95`），
  长阻塞写期间看门狗不会误报，基础设施现成；
- 次生竞态（修复过程中暴露）：`TerminateChild` 的 not-reaped 路径在 ≤2s 宽限循环之后，
  按裸 fd 号 `close(masterFd)`。若并发 `close()`（回收僵尸并置 `__masterFd=-1`）与新
  `pty.spawn` 复用同一 fd 号同时发生，迟到的 close 会关闭新 pty 的 master（实测：新 pty
  首次 write 报 `EBADF`，3/3 稳定复现）。fd 号不能作为所有权凭据；pty 设备本身也会被
  内核回收复用（`/dev/ttysN` 的 dev/ino 在复用后相同，fstat 身份校验区分不了）。因此修复
  采用两条措施：一是对象属性权威重读，并发关闭者必定先把 `__masterFd=-1`；二是
  `__writeCtx` 取消登记：关闭路径先置 ctx 的 `cancelFlag` 再 close，池循环在每次 write
  前检查该标志。已经进入 write() 系统调用的写不受影响：fd 号在系统调用入口已解析为原来的
  open file description，close 引发的 hangup 会以 EIO 唤醒它。

## 修复内容

- `modules/pty/pty_context.h`：`PtyAsyncContext` 增加 `writeData/writeLen/writeTotal/writeErr/writeErrno/cancelFlag`；
- `modules/pty/pty_adapter.cc`：
  - `PtyWrite` 双模式：协程上下文先 malloc 拷贝 payload（park 跨等待时，arg 槽内存没有
    生命周期保证），再交给阻塞池排空，`CoroUnblock` 回投，由 `CoroBlockWithCleanup` 衔接。
    resume 路径返回字节数或抛 `OSError`（消息含 errno 诊断）。非协程上下文（finalizer/
    embedder）保留内联排空加 native wait point（与 `pty.read` 的 finalizer 路径对齐）。
    EINTR 时重试：修复前 VM 的 SIGURG 抖动会把 EINTR 误判为写失败；
  - 对象登记 `__writeCtx`（单槽：并发写只保证最新登记的 drain 可取消；burst harness/TUI
    driver 是单写者形态）；`PtyClose`/`PtyFinalize`/`TerminateChild`/`PtyWait` 关闭前先
    取消在飞写；
  - `TerminateChild`/`PtyWait` 的关闭 fallback 改为先按 attr 权威重读，再 close；
- `SPEC_zh.md`/`SPEC_en.md` §12.3.11：`pty:write` 表格行 `同步 → 双模式`，补充边界情形
  （阻塞只影响该协程，VM 线程与其余协程照常调度）；
- Windows 侧 `pty_adapter_win.cc` 的 `PtyWrite`（WriteFile 内联阻塞）本轮未动，作为同类
  后续单独跟踪。

## 复现测试用例

- `tests/pty/test_pty_write_no_reader.al`（固定用例通过，连跑 3 轮）：主协程向
  `stty raw -echo; sleep 30` 子进程写约 1MB（raw 队列满后挂起），ticker 协程持续 tick。
  修复前 VM 线程被卡死，30s 后看门狗 abort 进程。2s 后 killer 协程终止子进程，挂起的写
  以 `OSError: pty closed during write` 结束。随后新 pty 写入往返正常，这是 fd 复用竞态
  的守卫；
- `tests/pty/test_pty_cjk_write.al` 回归通过（写路径字节计数 + CJK（中日韩文字）完整性）；
- `bash tests/run.sh --only pty` 28/28 × 3 轮通过；`--only watchdog` 通过。

## 残留窗口（记录在案）

1. 并发写同一 pty 对象：`__writeCtx` 只有单槽，仅最新登记的 drain 能被关闭取消。更早的
   drain 依赖 EIO/hangup 自然终止。fast-flowing（大量快速）写在 fd 号被复用后，理论上存在
   写错目标的窗口，归零需要内核级原语；实测形态是单写者，不受影响；
2. Windows `PtyWrite` 内联阻塞（ConPTY 输入管道）：同类形态，后续单独完成双模式；
3. `pty.read`/`pty.readBytes` 池路径的 fd 号复用错靶：与本票同类，关闭并复用后 poll/read
   打到无关 fd。本轮未动，登记为后续工作，同样的 `__writeCtx` 式取消登记机制可以复用。
