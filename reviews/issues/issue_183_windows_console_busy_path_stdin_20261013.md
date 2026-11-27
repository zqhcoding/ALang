# 183: [vm/coroutine] Windows 忙碌主路径的 console stdin 交付（record-vs-keystroke 消费协议缺失）

- **问题编号**: 183
- **问题分类**: VM 事件循环与 Windows 控制台输入（忙碌路径 fd 饥饿，平台变体）
- **风险等级**: 中-高（与 #182 同构：下游 TUI 主循环以 `channelSelect` 帧等待持续执行指令时，
  park（协程挂起）在 console stdin 上的读者得不到唤醒；Windows 上的用户表现与 #182 的 macOS 冻结同型）
- **日期**: 2026-10-13
- **状态**: resolved（2026-11-07 审计方验收：record-vs-keystroke 协议（15b7bb2c 提交的 stdin 按键门控
  加忙碌路径轮询）diff 审读通过；Windows 主机 pty 全绿记录在案，因平台受限，按代码审阅结论验收）


## 现象

Windows 控制台（含 ConPTY）下，`CONIN$` 会以非键入记录（焦点/指针事件）报告
"records pending"。`PollStdinOnce`（Windows 分支）与 `StdinReadyCallback`（Windows
prelude）据此触发：`DrainConsoleRecords` 取出非键记录，`PushInputQueue` 入队的不是键数据，
但仍然调用 `TakeStdinBlockedCoros()` 唤醒全部等待者。等待者醒来发现队列为空，只能重新
park。`drive.cc` 的既有注释明确记录过这种情况（"a poll during another coroutine's execution
can fire StdinReadyCallback spuriously under a pseudo-console ... clearing
stdinBlockedCoros_ and starving feedInput-driven pairs"）。这正是 Windows 的 stdin
交付被收敛到"完全停滞才进入的 RunEventLoop 路径"的历史原因。#182 在忙碌非等待路径
补的守卫若在 Windows 启用，会重新引入这个问题。

## 根因方向

忙碌路径的 stdin 交付需要一个 record-vs-keystroke 消费协议：判定 pending 记录中
是否含真实键数据（`DrainConsoleRecords` 抽取后按记录类型或键状态过滤），仅在确有键
数据入队时唤醒等待者。或采用"唤醒但不注销"的幂等唤醒：等待者醒来发现无数据时保持
注册，等待者自身重新 park 的前后由 mutex 临界区保证不丢唤醒。两条路线都需要 ConPTY
伪控制台的实测覆盖（records 上报时的抖动情况是主要风险）。

## 影响

Windows 上与 #182 同型的应用（忙碌主循环加 console stdin 读者）存在输入饥饿；
当前通过维持 #182 之前的交付语义（只在完全停滞路径交付）来规避功能回归，饥饿本身未修。

## 复现命令

```
powershell tests\run.ps1 -only pty
# 在启用忙碌路径 stdin 守卫（#182 的 drive.cc 守卫块去掉 #ifndef _WIN32）后：
#   pty/test_pty_liveness_key_response.al 与 pty/test_pty_popen_console_mode.al 回归
# 当前树（守卫 POSIX-only）：两者 PASS，Windows 忙碌路径交付维持原状
```
