# 508 — [lang/c/vm event_loop/高] Windows 下 WatchFd/UnwatchFd 的注册唤醒把单次事件循环在首轮就停掉

- **类别**: 运行时事件循环（Windows WSAPoll 后端）
- **风险**: 高（事件循环单次运行的 fd 监视契约被注册唤醒破坏；C++ UT `tests/ut/event_loop` 在 Windows 上 154 行断言失败）
- **日期**: 2026-12-17
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-17 开发方修复，待审计方验收）

## 实测行为

`tests/ut/event_loop`（test_event_loop.cc）在 Windows 上失败，断言点 154 行 `assert(g_fdFired)`：
TestFdWatch 注册 TCP 套接字读监视后 50ms 才有对端数据，`RunEventLoop` 只调用一次，回调未触发。
基线记录（`docs/agents/baselines.md` 2026-12-16/17 的 Windows 全量套件）显示该 UT 为本机预存失败；
2026-12-08 的 Windows 基线（commit bf3a596fa）还没有这个失败。

## 根因

commit 4b6e37245（2026-12-10，#451 修复"watcher 变更要唤醒阻塞中的 WSAPoll"）让 Windows 的
`WatchFd`/`UnwatchFd` 发一条唤醒数据报（`WakeupEventLoop`）。该数据报没有随行任何 posted 回调。
Windows 的唤醒处理分支（`RunEventLoop`，pollfds[0] = wakeupFd）无条件
`ProcessPostedCallbacks` + `loop->stopped = true` + break——把"唤醒到达"一律当作"让出调度器"。

时序：`WatchFd` 在进入 `RunEventLoop` 之前发出自唤醒数据报 → 首轮 `WSAPoll` 立即返回（数据报
可读，对端数据还没到）→ 唤醒分支把 posted 队列（空）清掉后停掉循环 → 对端 50ms 后写入的数据
无人再 poll → `g_fdFired` 保持 false → 断言失败。UT 只跑一次 `RunEventLoop`，生产代码是调度泵
反复进入所以被掩盖（每次进入都会重置 stopped）；同类暴露还有 Test 5（MultiEvent，279-280 行断言
永远到不了）与 Test 8（StdinWatch 的优雅失败路径）。

POSIX 分支没有这个问题：Linux/macOS 在 `RunEventLoop` 入口先排干各自的 stop 通道陈旧令牌，且
postFd/postPipe 分支停循环的前提是"确实投递了回调"。

## 修复

1. `ProcessPostedCallbacks` 返回本次实际调用的回调数（POSIX 分支调用点忽略返回值）。
2. Windows `RunEventLoop` 入口（`#elif defined(_WIN32)` 处）先排干唤醒套接字里的陈旧数据报
   （非阻塞 recvfrom 循环，镜像 Linux stopFd / macOS stopPipe 的入口排干）。
3. 唤醒分支只在 `drained > 0`（本次唤醒真的投递了回调）时停循环让出调度器；空队列的注册唤醒
   消耗数据报后继续本轮 pollfd 派发，下一轮重建的 poll 数组带上新注册的 fd。#451 要修的
   "阻塞中的 poll 收不到新注册"由唤醒本身解决，与停不停循环无关。
4. Windows 的 `AddTimer` 仍不唤醒阻塞中的 poll（同类 sibling gap，与 #451 为 watcher 修的形状
   相同），随本单记录，不在本单范围内。

## 守卫

`tests/ut/event_loop/test_event_loop.cc`（既有）：修复前 Windows Test 3 在 154 行中止；
修复后 Test 3 通过、Test 5 可达其断言、Test 8 获得真实的通过路径（PollStdinOnce 的 50ms 轮询
节奏能在超时定时器之前读到管道数据）。macOS 本地 12/12 通过（POSIX 分支行为不变）。

## 复现命令

```
# Windows 主机构建后
build\lang\ut_event_loop.exe        # 修复前 Test 3 abort（exit 非 0）
```
