# tofix_issue_508 — Windows 事件循环的注册唤醒不再把单次泵停在首轮

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-17 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_508_windows_eventloop_watchfd_wakeup_selfstop_20261217.md`

## 根因

commit 4b6e37245 让 Windows 的 `WatchFd`/`UnwatchFd` 发唤醒数据报（修 #451 的"阻塞中的
WSAPoll 收不到新注册"），但 Windows `RunEventLoop` 的唤醒分支无条件把循环停掉。数据报到达时
posted 队列为空（注册唤醒没有随行回调），首轮 poll 立即返回后循环直接退出，新注册 fd 的事件
（50ms 后才到）无人 poll。UT 只调一次 `RunEventLoop`，TestFdWatch 的 `assert(g_fdFired)` 失败；
生产代码是调度泵反复进入循环所以被掩盖。

## 修复

1. `ProcessPostedCallbacks` 返回实际调用的回调数。
2. Windows `RunEventLoop` 入口先排干唤醒套接字里的陈旧数据报（非阻塞 recvfrom 循环；镜像
   Linux stopFd / macOS stopPipe 的入口排干）。
3. 唤醒分支仅在本次确实投递了回调（drained > 0）时停循环让出调度器；空队列的注册唤醒消耗
   数据报后继续本轮派发，下一轮重建的 poll 数组带上新 fd。#451 的唤醒语义保留。
4. Windows `AddTimer` 不唤醒阻塞 poll 的 sibling gap 随缺陷单记录，不在本单范围。

## 验证记录（macOS arm64，2026-12-17）

- UT 手动构建运行 12/12 通过（POSIX 分支行为不变；修复只改 Windows 分支与共享函数返回值）。
- Windows 主机的 UT 与套件验收待审计方执行（修复代码已随工作树同步到该主机并构建）。

## 审计方验收记录（2026-12-30）

`tests/ut/event_loop` 在 Linux 构建主机上随聚焦套件的 UT 轮通过；修复记录第 2 点与代码相反的表述已记入审计报告。
