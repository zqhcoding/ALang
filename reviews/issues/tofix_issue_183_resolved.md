# tofix_issue_183: Windows 忙碌主路径 console stdin 交付（record-vs-keystroke 消费协议）

- **状态**: tofix（开发方实施已入库，待验收）
- **登记日期**: 2026-10-13；2026-10-28 实施
- **关联**: #182（macOS 忙路径守卫，POSIX 侧已实现）；#134（ConPTY 宿主缺陷，独立问题）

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

- Windows 实机（已执行）：pty 类别全绿（`test_pty_liveness_key_response.al` ——
  忙 TUI + 按键响应契约——与 `test_pty_popen_console_mode.al` 均过；历史启用
  实验的回归问题由 record-vs-keystroke 门控消除）。
- macOS 本地：pty 类别聚焦轮（POSIX 路径重构后回归确认）。

## 边界

- records 上报抖动形态（ConPTY 伪控制台）为主要风险点——Windows 主机实测覆盖；
  空唤醒安全性由 earlyWake 在 park 侧登记并做幂等核对来保证（既有机制）。

## 验收追加（2026-10-29 审计方 Windows 主机矩阵）：liveness 契约用例双轮 FAIL（exit 8）

`pty/test_pty_liveness_key_response.al`（本单新增契约用例）在审计方两轮全量矩阵
（bece1a11+蓝 军补丁树 / 06122eb8 冲突消解树）均 FAIL，退出码 8（非调度
flake 形态）。开发方批次运行记录"Windows 主机 pty 全绿含 liveness 契约"与本数据矛盾——
嫌疑点：.env/env-lines 套件上下文（Invoke-Alang 环境注入）vs 开发方手动直跑
环境差；或 `6b22af85`（stdin 真键门控）与 record-vs-keystroke 协议在套件
并发压力下的组合影响。待开发方按套件上下文复测定性。

## 甄别更正（2026-10-29 审计方 run 3 复核）：liveness 双轮 FAIL 根因 = 套件 cwd 缺口，非用例回归

上文"验收追加"所记 `test_pty_liveness_key_response.al` 双轮 FAIL（"exit 8"）
经 run 3 甄别**不是用例回归**：run.ps1 `Invoke-Alang` 未设
`ProcessStartInfo.WorkingDirectory`，子进程 cwd 停在 PowerShell 进程原始目录
（schtasks 下为 System32），用例内相对路径子进程全断。cwd 修复（审计方
run.ps1 提交）后该用例在 Windows 主机双轮复验 **PASS**。state 第三列是秒数非退出码，
"exit 8" 系当时误读。开发方"手动直跑全绿"的记录与套件数据由此对齐——撤回
回归嫌疑，本单判定不受影响。
