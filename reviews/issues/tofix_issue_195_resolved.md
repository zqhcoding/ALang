# tofix_issue_195: TUI 空闲态 100% CPU：kqueue 孤儿过滤器 + stdout 零进展自旋 + 现场排查信息洪泛

## 根因（定案，见 issue 单三层）

1. **kqueue 孤儿过滤器（主因）**：`UnwatchFd` 将 READ+WRITE 两个 `EV_DELETE`
   合并在一个 kevent 调用里。kqueue 顺序应用 change list，并在第一个失败处停止。
   stdout 只注册过 WRITE，READ 的删除返回 ENOENT，于是 WRITE 的删除被跳过，而用户态
   watcher 表项已擦除。此后内核电平触发的 WRITE 过滤器持续就绪，事件派发到空表，
   变成纯丢弃循环，RunEventLoop 以 100% CPU 空转直到进程退出。
2. **stdout 零进展热自旋**：写者 EAGAIN 停车后，在"报告可写但 write() 零进展"的 tty 上，
   电平触发的 WRITE 监视每次 poll 都立即重触发回调。
3. **现场排查信息发射洪泛（放大器）**：对象跨轮振荡重首 grace，
   `EmitVictimRefHistory` ~30K 行/s 灌 stderr/pty。

## 修复（`72b687e2`）

- `UnwatchFd` 与 `WatchFd` REBIND 两处：每个 delete 改为独立的 kevent 调用，
  不再可能留下孤儿过滤器。
- `StdoutWritableCallback` 统计排空字节数，零进展时撤除监视并设 25ms 一次性重试
  定时器（`StdoutWatchDismissForBackoff` / `StdoutBackoffRearmAndDrain`，退避期
  注册路径跳过重挂）。
- `EmitVictimRefHistory` 发射预算与 `AL_SWEEPLIVE_ECHO` 对齐（默认 4 个受害对象，
  独立递减计数），环数据全量保留，供 dead-object bust 回放。

平台审计：Linux epoll（单操作 DEL/原子 MOD/timerfd 直读）与 Windows WSAPoll
（每轮重建 poll 集/阻塞写/有界超时）均无同类缺陷。

## 验证记录

- 修复前：pty 背压探针空闲窗 CPU 89-100%，EVDBG `ident=1 filter=-2 data=1024`
  每 poll 立即返回（14 秒 158 万行）。
- 修复后：同场景子进程总 CPU 0.29s/14s（ps -M 全线程 ≤0.6%），EVDBG 仅剩
  250ms 空闲轮询与 25ms 退避定时器。
- 吞吐健全性：20 万行 stdout 至消费方 1.32s 完成（退避无误伤）。
- 本会话全量门禁主轮 io/pty 类别全部通过（test_stdout_park_pty_slow_reader、
  test_stdout_backpressure_pty_reader 等），无新回归。

## 状态

tofix（等待审计方验收）
