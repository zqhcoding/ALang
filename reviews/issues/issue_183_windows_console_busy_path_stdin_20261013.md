# 183 — [vm/coroutine] Windows 忙碌主路径的 console stdin 交付（record-vs-keystroke 消费协议缺失）

- **问题编号**: 183
- **问题分类**: VM 事件循环 × Windows 控制台输入（忙碌路径 fd 饥饿，平台变体）
- **风险等级**: 中-高（与 #182 同构：下游 TUI 主循环以 `channelSelect` 帧等待持续执行指令时，park 在 console stdin 的读者得不到唤醒；Windows 用户面与 #182 的 macOS 冻结同型）
- **日期**: 2026-10-13
- **状态**: open
- **发现路径**: #182 修复过程中首次尝试让忙碌路径直查 `PollStdinOnce` 时暴露：Windows 臂启用同一守卫后，两个 console-path 套件用例（`pty/test_pty_liveness_key_response.al`、`pty/test_pty_popen_console_mode.al`）回归失败（独立单跑均 PASS，套件负载下顽固失败）

## 现象

Windows 控制台（含 ConPTY）下，`CONIN$` 会以**非键入记录**（焦点/指针事件）报告
"records pending"。`PollStdinOnce`（Windows 臂）与 `StdinReadyCallback`（Windows
prelude）据此触发：`DrainConsoleRecords` 抽走非键记录、`PushInputQueue` 无键数据、
但仍 `TakeStdinBlockedCoros()` 唤醒全部等待者——等待者醒来发现队列为空，re-park。
`drive.cc` 既有注释明确记录过该形状（"a poll during another coroutine's execution
can fire StdinReadyCallback spuriously under a pseudo-console ... clearing
stdinBlockedCoros_ and starving feedInput-driven pairs"），这正是 Windows 的 stdin
交付被收敛到"完全停滞才进入的 RunEventLoop 路径"的历史原因。#182 在忙碌非等待路径
补的守卫若在 Windows 启用，重新打开该窗口。

## 根因方向

忙碌路径的 stdin 交付需要一个**record-vs-keystroke 消费协议**：判定 pending 记录中
是否含真实键数据（`DrainConsoleRecords` 抽取后按记录类型/键状态过滤），仅在确有键
数据入队时唤醒等待者；或采用"唤醒但不清册"的幂等唤醒（等待者醒来发现无数据时保持
注册，等待者自身 re-park 前后由 mutex 关键区保证不丢唤醒）。两条路线都需要 ConPTY
伪控制台的实测覆盖（records 上报的抖动形态是主要风险）。

## 影响

Windows 上与 #182 同型的应用（忙碌主循环 + console stdin 读者）存在输入饥饿；
当前以"维持 #182 之前的交付语义"（完全停滞路径交付）规避功能回归，饥饿未修。

## 复现命令

```
powershell tests\run.ps1 -only pty
# 在启用忙碌路径 stdin 守卫（#182 的 drive.cc 守卫块去掉 #ifndef _WIN32）后：
#   pty/test_pty_liveness_key_response.al 与 pty/test_pty_popen_console_mode.al 回归
# 当前树（守卫 POSIX-only）：两者 PASS，Windows 忙碌路径交付维持原状
```
