# tofix_issue_577 — 管道 stdin 的 EOF 唤醒已停泊的读取协程（#577）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-27 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_577_windows_pipe_stdin_eof_wake_20261227.md`

## 根因回顾

Windows 管道 stdin 读取线程 `VM::StdinPipeReaderLoop` 的 EOF 分支压入哨兵、标记流关闭
后直接退出，没有像数据分支那样向事件循环投递唤醒回调；事件循环在读取线程运行期间不再
轮询管道，已停泊的读取协程因此没有唤醒源。

## 修复内容

- `lang/c/vm/core/io/stdio.cc`：抽出 `PostStdinReaderWake(VM*)`（投递回调：解除全部 stdin
  停泊协程并重启事件循环），数据分支与 EOF 分支都调用它。

## 守卫

`tests/io/test_stdin_readraw_partial_eof_wake.al`：父进程写入不足量的数据，等待子进程再次
停泊后 `closeStdin()`；断言 `readRaw(16)` 返回已到达的 5 字节、随后的 `readLine()` 为
void、整个过程在 6 秒内完成（远早于子进程 8 秒的看门狗）、子进程退出码 0。

## 验证（2026-12-27）

- Windows 主机（树 6e62f5fe2 + 修复）：修复前探针在默认调度与 `AL_CO_MN=2` 两种形态下
  均在 8 秒上界处判负；修复后守卫通过。
- macOS：守卫通过（POSIX 路径本就正确，守卫作为回归面常驻）。

## 审计方验收记录（2026-12-30）

守卫 `tests/io/test_stdin_readraw_partial_eof_wake.al` 在四种调度模式下通过（需设置 AL_TEST_BIN 直跑）；Windows 臂以开发方记录与实机轮为准。
