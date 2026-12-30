# tofix_issue_263 — Windows 事件循环定时器分辨率提升到 1ms（#263）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-23 开发方修复完成，待 Windows 验证补记与审计方验收）
- **对应缺陷单**: `reviews/issues/issue_263_windows_timer_granularity_20261105.md`

## 根因

事件循环的 Windows 等待路径未提升定时器分辨率，系统默认调度粒度（实测 ~15.6ms）使
1ms select 循环把墙钟时间放大 16 倍：15ms 以内的毫秒定时全部晚触发。#256 修复后 1ms
park 变为真实等待，本缺口随之显形。

## 修复内容

按业界通行做法（浏览器与多媒体库对 Windows 调度粒度的处理），`RunEventLoop` 入口挂
`TimerResolutionGuard`（RAII，`timeBeginPeriod(1)`/`timeEndPeriod(1)`，OS 按进程引用
计数嵌套），`winmm.lib` 经 `#pragma comment` 链接。循环的全部退出路径由析构覆盖；嵌套
`RunEventLoop` 由 OS 计数正确恢复。

评估记录：高精度可等待定时器（`CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`，Win10 1803+）
需要改造 WSAPoll 的等待结构（超时改由定时器句柄等待提供），侵入面大；`timeBeginPeriod`
一行 RAII 即覆盖全部阻塞等待（WSAPoll 超时、Sleep、条件变量定时等待同受益），先落此方案。

## 守卫

macOS 侧事件循环+coroutine 聚焦套件（改动均在 `_WIN32` 分支内，macOS 行为不变）。

## 验证记录（2026-12-23）

- macOS 侧事件循环+coroutine 聚焦套件全绿。
- Windows 主机粒度实测（修复后，`tests/handover/win_timer_granularity/probe.al`，
  20 次均值）：1ms→1.34ms、2ms→2.39ms、5ms→5.75ms、10ms→10.79ms、15ms→15.78ms、
  20ms→21.19ms、32ms→32.72ms——~15.6ms 粒度地板消失，全部时延落到请求值 ±1ms 内。
  macOS 对照（同探针）：1ms→1.51ms、5ms→6.49ms、10ms→12.92ms。
- 修复前形态（单内实测记录）：≤15ms 的毫秒定时全部晚触发至 ~15.6ms 量级。

## 审计方验收记录（2026-12-30）

代码审读通过；审计方在 Windows 构建主机上以当前 HEAD 复跑 `tests/handover/win_timer_granularity/probe.al`，结果记入审计报告。
