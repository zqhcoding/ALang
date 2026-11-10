#280 — [模块/pty·高] pty:write 在 VM 线程内联阻塞排空：子进程不读 stdin 时楔死 VM 线程（watchdog abort），并发 close 复用 fd 号可关到无关 pty

- **分类**: 模块运行时（pty × 双模式契约缺口 + fd 号复用竞态）
- **风险**: 高：`co` 中对不读 stdin 的子进程（raw 模式 TUI 最典型）调用 `pty:write`，master fd 输入缓冲写满后 `write()` 在 VM 线程上永久阻塞 → 心跳停滞 → 看门狗 SIGURG 抢占 4 轮无法打断原生调用 → `DumpAndAbort` 全进程（rc=134）。自然写法（TUI harness 注入按键/滚轮事件）极易踩中；同文件 `pty.read`/`pty.readBytes` 早已双模式化，唯独 write 漏掉
- **日期**: 2026-11-10（freeaccess e2e `tests/e2e/burst.al` 压测复现，crash dump 落盘 `/var/folders/.../alang_crash/`）
- **状态**: fixed（本轮落地：PtyWrite 双模式 + TerminateChild/PtyWait 迟到 close 的 attr 权威重读 + `__writeCtx` 取消登记；SPEC §12.3.11 同步更新；钉测 `tests/pty/test_pty_write_no_reader.al`）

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
- 事件环 18 条 timer 完成记录后停摆，libpty 的 pool-probe 定时器 32s 未触发（VM 线程楔死，事件循环停摆）；
- POSIX 下规范的子进程（canonical 模式）缓冲满时**丢弃输入不背压**（master write 不阻塞）——raw 模式队列满才阻塞 master write，这正是 burst 压测中 TUI 子进程（raw 模式）踩中的形态；
- 内核佐证（最小 C 探针）：SIGTERM 杀掉会话首进程后，后续 master write 立即 `EIO`（BSD tty hangup，孤儿持有 slave fd 也不阻止 hangup）——这也是修复后 kill 能及时解除挂起写的原因。

## 源码证据

- `modules/pty/pty_adapter.cc`（修复前）：`PtyWrite` 在 `BeginNativeWait` 包裹内联 `write()` 循环排空——执行器线程被无界阻塞；`PtyRead`/`PtyReadBytes` 已是 `BlockingWorkQueue::Submit` + `CoroBlockWithCleanup` + `resumeContext` 双模式（同文件 319/739 行），write 缺席；
- 看门狗语义：`lang/c/vm/sysmon.cc` heartbeat-stall 检查（POSIX 4 轮 SIGURG 抢占失败后 `DumpAndAbort`）；SPEC §24.3「线程池等待通过 completion probe 保持泵非静止」——`BlockingWorkQueue::Submit` 自动带 probe 计数（`modules/common/blocking_queue.cc:127/95`），长阻塞写期间看门狗不误报，基础设施现成；
- **次生竞态（修复过程中暴露）**：`TerminateChild` 的 not-reaped 路径在 ≤2s 宽限循环**之后**按裸 fd 号 `close(masterFd)`——并发 `close()`（回收僵尸并置 `__masterFd=-1`）+ 新 `pty.spawn` 复用同一 fd 号时，迟到的 close 会**关闭新 pty 的 master**（实测：新 pty 首次 write 报 `EBADF`，3/3 稳定复现）。fd 号不可作为所有权凭据；pty 设备本身也会被内核回收复用（`/dev/ttysN` 的 dev/ino 在复用后相同，fstat 身份校验无法区分），故采用**对象属性权威重读**（并发关闭者必先置 `__masterFd=-1`）+ **`__writeCtx` 取消登记**（关闭路径先置 ctx 的 `cancelFlag` 再 close，池循环每次 write 前检查；已进入 write() 系统调用的写不受影响——fd 号在 syscall 入口已解析为原 open file description，close 的 hangup 会以 EIO 唤醒它）。

## 修复内容

- `modules/pty/pty_context.h`：`PtyAsyncContext` 增加 `writeData/writeLen/writeTotal/writeErr/writeErrno/cancelFlag`；
- `modules/pty/pty_adapter.cc`：
  - `PtyWrite` 双模式：协程上下文 malloc 拷贝 payload（park 跨等待的 arg 槽内存无生命周期保证）→ 阻塞池排空 → `CoroUnblock` 回投 → `CoroBlockWithCleanup`；resume 路径返回字节数或抛 `OSError`（消息含 errno 诊断）；非协程上下文（finalizer/embedder）保留内联排空 + native wait point（与 `pty.read` 的 finalizer 路径对齐）；EINTR 重试（修复前 VM 的 SIGURG 抖动会把 EINTR 误判为写失败）；
  - 对象登记 `__writeCtx`（单槽：并发写只保证最新登记可取消——burst harness/TUI driver 为单写者形态）；`PtyClose`/`PtyFinalize`/`TerminateChild`/`PtyWait` 关闭前先取消在飞写；
  - `TerminateChild`/`PtyWait` 的关闭 fallback 改为 attr 权威重读后再 close；
- `SPEC_zh.md`/`SPEC_en.md` §12.3.11：`pty:write` 表格行 `同步 → 双模式`，补边界情形（阻塞只影响该协程，VM 线程与其余协程照常调度）；
- Windows 侧 `pty_adapter_win.cc` 的 `PtyWrite`（WriteFile 内联阻塞）本轮未动，作为同类后续单独跟踪。

## 复现测试用例

- `tests/pty/test_pty_write_no_reader.al`（**钉测 PASS**，3 轮 ×）：主协程向 `stty raw -echo; sleep 30` 子进程写 ~1MB（raw 队列满 → 挂起），ticker 协程持续 tick（修复前 VM 线程被楔死、30s 后看门狗 abort 进程）；2s 后 killer 协程 kill 子进程，挂起写以 `OSError: pty closed during write` 结算；随后新 pty 写入往返正常（fd 复用竞态守卫）；
- `tests/pty/test_pty_cjk_write.al` 回归 PASS（写路径字节计数 + CJK 完整性）；
- `bash tests/run.sh --only pty` 28/28 × 3 轮 PASS；`--only watchdog` PASS。

## 残留窗口清单（记录在案）

1. 并发写同一 pty 对象：`__writeCtx` 单槽，仅最新登记的 drain 可被关闭取消；更早的 drain 依赖 EIO/hangup 自然终止（fast-flowing 写在 fd 号被复用后有理论上的错靶窗口——需要 kernel 级原语才能归零，实测形态单写者不受影响）；
2. Windows `PtyWrite` 内联阻塞（ConPTY 输入管道）：同类形态，后续单独落地双模式；
3. `pty.read`/`pty.readBytes` 池路径的 fd 号复用错靶：与本票同类（关闭+复用后 poll/read 打到无关 fd）——本轮未动，登记为后续（同样的 `__writeCtx` 式取消登记可复用）。
