# 577 — [VM io/Windows/高] 管道 stdin 的 EOF 不唤醒已停泊的读取协程：子进程永久挂死

- **分类**: VM io（Windows 管道 stdin 读取线程 / 协程停泊唤醒）
- **风险**: 高（挂死：父进程在子进程消费完已到达的数据并再次停泊之后关闭 stdin 写端时，
  子进程中等待更多字节的 `readRaw(n)`/`readLine()` 永不返回，父进程 `wait()` 随之永久
  阻塞；默认调度与 Forced-Parallel 调度均复现）
- **日期**: 2026-12-27
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-27 开发方修复完成，待审计方验收）

## 现象（实测，Windows 主机，树 6e62f5fe2）

父进程 `os.spawn` 启动子进程 `al --code "b = readRaw(16)\nprint(b.len)"`，写入 5 字节
`hello`，等待 1 秒让子进程消费这 5 字节并因不足 16 字节再次停泊，然后 `closeStdin()`。
子进程 8 秒内没有任何输出（探针判定 HUNG），父进程放弃等待。默认调度与
`AL_CO_MN=2` 两种形态结果一致。父进程若调用 `p.wait()` 即永久阻塞。

对照：父进程写入后**立即** `closeStdin()` 时子进程正常返回。差别在于时序——写入端在
读取线程取得 EOF 之前就已关闭时，EOF 哨兵先于读取协程的下一次运行入队，协程恢复后直接
看到哨兵；写入端在协程再次停泊之后才关闭时，没有任何事件再唤醒它。

## 关键鉴别事实

- macOS 与 Linux 不受影响：POSIX 的 `StdinReadyCallback` 在 EOF 分支压入哨兵后唤醒全部
  停泊的读取协程。
- Windows 控制台与非管道句柄的 EOF 分支同样带唤醒；只有管道读取线程的 EOF 分支缺失。
- 与 #512 的关系：#512 记录 Windows 主轮一个管道 stdin 用例 30 秒挂死、52 次定向复现
  未再现。本单的时序窗口（子进程在 EOF 落地前再次停泊）能解释一次性的偶发挂死，但是否
  为同一次现象没有证据，#512 保持独立。

## 根因

`lang/c/vm/core/io/stdio.cc` 的 `VM::StdinPipeReaderLoop`：数据分支在入队后经
`PostCallback` 唤醒停泊的读取协程；EOF 分支只压入空串哨兵并调用 `MarkInputClosed()`
（该函数只置位 `inputClosed_`，不唤醒任何人）后退出线程。事件循环一侧在读取线程启动后
不再轮询管道（`stdinPipeExternal`），因此停泊的协程在 EOF 之后没有任何唤醒源。

## 复现命令

```
cd <checkout>
# Windows：守卫在修复前的二进制上于 8 秒上界处判负
output\bin\al.exe tests\io\test_stdin_readraw_partial_eof_wake.al
```

守卫：`tests/io/test_stdin_readraw_partial_eof_wake.al`（三平台；子进程带 8 秒看门狗，回归
时以非零码退出而不留永久阻塞的进程）。

## 修复方向

管道读取线程的 EOF 分支与数据分支共用同一个唤醒过程：哨兵入队后向事件循环投递唤醒回调，
由它解除停泊并重启事件循环。

## 验收标准

1. 守卫在三平台通过，修复前的 Windows 二进制上判负。
2. `tests/os/test_os_spawn_edges.al` 的 `closeStdin` 形态与 `tests/io` 的管道 stdin 用例
   保持通过。
