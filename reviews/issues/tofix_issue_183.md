# tofix_issue_183 — Windows 忙碌主路径 console stdin 交付（record-vs-keystroke 消费协议）

- **状态**: tofix（红方实施落树待验收）
- **登记日期**: 2026-10-13；2026-10-28 实施
- **关联**: #182（macOS 忙路径守卫，POSIX 已落）；#134（ConPTY 宿主缺陷，独立面）

## 实施

1. **唤醒许可（record-vs-keystroke）**（stdio.cc）：`DrainConsoleRecords` 改返回
   "是否推送了真实键数据"；`StdinReadyCallback` 的 Windows 四分支（VT 读/记录
   排水/CONIN-Q 排水/重定向读）统一产出 `produced` 判定，**仅 produced=true 时**
   `TakeStdinBlockedCoros` 唤醒等待者；EOF 哨兵与真实数据同许可。记录型 firing
   （焦点/指针/key-up——CONIN$ 的历史伪信号源）静默消费噪声记录、**保留等待者
   注册**——空唤醒/重停泊抖动链从结构上消除。ConPTY 管道路径的读取线程自带
   唤醒回调，不受影响。
2. **忙路径守卫启用**（drive.cc）：#182 的忙路径 stdin 轮询臂移除 `#ifndef
   _WIN32` 门（stdout 臂维持 POSIX-only）——Windows TUI 忙主循环下的 stdin
   读者不再依赖"完全停滞"才交付；记录型伪信号由协议层过滤，不再需要以饥饿
   换正确。

## 测试（与实施同提交）

- w2 实机（已执行）：pty 类别全绿（`test_pty_liveness_key_response.al` ——
  忙 TUI + 按键响应契约——与 `test_pty_popen_console_mode.al` 均过；历史启用
  实验的回归面由 record-vs-keystroke 门控消除）。
- macOS 本地：pty 类别聚焦轮（POSIX 路径重构后回归确认）。

## 边界

- records 上报抖动形态（ConPTY 伪控制台）为主要风险面——w2 实测覆盖；
  空唤醒安全性由 earlyWake 登记在 park 侧的幂等对账兜底（既有机制）。
