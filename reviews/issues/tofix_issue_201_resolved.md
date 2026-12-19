# 201 — 重负载 tty 输入消化后进程退出在 teardown 阶段挂起（tcsetattr 排空等待）

状态为 tofix（挂起形态已修复；SIGSEGV 形态待 ASan 阶段复核）。开发方完成挂起形态的定位与修复，待审计方按发现单验收（`reviews/issues/issue_201_vm_teardown_hang_segv_20261025.md`）。

## 树内复现（新增守卫）

`tests/pty/test_pty_input_flood_quit.al`：子进程进入 raw 模式，用 `readRaw(1)` 消化 44000 字节的 SGR 鼠标事件洪泛，打印 DRAINED 后立即 `setRawMode(false)` 并 `exit(0)`；父进程把洪泛写入 pty 主端，要求子进程 30 秒内以退出码 0 被收割。

修复前在 macOS arm64 Release 上 5/5 复现挂起：子进程消化完全部输入、打印 DRAINED，然后停在 `setRawMode(false)` 不退出，watchdog 报 VM 线程心跳停摆。决定性栈（watchdog 转储关键行，原始文件不入库）：

```
Reason: VM thread heartbeat stall / No VM progress for 32 seconds
  0 __ioctl
  1 tcsetattr
  2 lang::vm::VM::IntrRead(...)
  3 lang::vm::VM::InstCallIntrin(long)
  4 lang::vm::VM::RunCoroSlice(...)
```

## 根因

`setRawMode` 的 termios 恢复用 `tcsetattr(STDIN_FILENO, TCSAFLUSH, ...)`。TCSAFLUSH 语义是"等 fd 上已写输出全部发送完毕后才生效"——pty 主端（下游 harness、终端复用器）停止读取时，从端的输出队列永远排不空，恢复调用的 ioctl 永不返回，整个退出路径挂死。洪泛会话恰好保证子进程在退出前有未读输出滞留在队列里（DRAINED 行），所以"重负载输入后退出"稳定触发，短会话不触发——与发现单的负载相关性一致。`EnableRaw` 的进入调用和 atexit 恢复（崩溃处理器的终端还原）同形。

## 修复

`lang/c/vm/core/io/terminal.cc` 三处 termios 切换全部改为 `TCSANOW`（立即生效，不等待输出排空）：`EnableRaw`、`DisableRaw`、`AtExitRestoreTerm`。进入 raw 模式时旧的 flush-on-entry 语义用显式的 `tcflush(TCIFLUSH)` 保留（非阻塞的输入丢弃）。Windows 路径的 `SetConsoleMode` 本身不阻塞，无需改动。

## 验证

- 守卫直跑 5/5 全部以退出码 0 通过（修复前 0/5）。
- `bash tests/run.sh --only pty,io` 三轮 70/70 全绿（raw 模式契约守卫 `test_pty_rawmode_*` 与 readLine/readRaw 系列不受影响）。
- 形态 A（REFREC unref 序列中途 SIGSEGV）未在树内复现，待 ASan 阶段以同一守卫复核。
