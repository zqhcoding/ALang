# tofix_issue_299 — 退出收尾对 stdout resume state 的 invalid free（已处理完毕）

- **状态**: resolved（2026-11-20 随 #298 生命周期契约修复一并解决）
- **登记日期**: 2026-11-19
- **关联**: `issue_299_vm_teardown_stdout_state_invalid_free_20261119.md`；
  修复 `4e1e77691`；守卫 `tests/pty/test_stdout_cancel_wakeup.al`

## 定案

崩溃点已在二进制级确认：`~VM → CleanupCoroNativeContexts+0x54` 的
`delete st`（UUID 一致的二进制反汇编，+0x50 处为 `bl __ZdlPv`，不是虚表路径），
即对一个已释放或已失效的 `StdoutWriteState` 再次释放。触发链与 #298 同族：
死 waiter 不被剪除、唤醒又被拒绝消费，使 cancel 竞争下 stdout state 的
所有权记账失衡。宿主 TUI 应用（frame pipeline worker 协程 + timer 高频 +
退出期渲染写）的负载形态恰好进入该窗口。

## 修复内容

`4e1e77691`（与 #298 共用）：
- `StdoutTeardown` 补 `EraseStdoutLockWaiter`；
- `WakeNextStdoutWaiter` 弹出直到唤醒被接受。

## 复验记录

- 蒸馏全形态 × ASan（修复后，收尾路径首次可达）：12/12 干净；修复前形态
  被 watchdog abort 截断（abort 跳过 `~VM`——蒸馏扫描此前始终未命中本签名
  的原因）；
- 宿主快照 aui@400f4a4 × ASan 单一化环境（打包副本换符号链接 + 预载）：
  修复前二进制 4/4 干净、修复后 4/4 干净；
- 守卫 `tests/pty/test_stdout_cancel_wakeup.al` 双构建绿 + `--only pty`
  四轮绿。

## 证据限制

原始触发依赖宿主 11-19 当日工作树（开发中未提交状态，不可复得），快照
复现尝试未命中。ASan 精确交错报告不可得，确认依据为崩溃点的指令级排查 +
触发链与 #298 的同族性 + 修复后各形态崩溃消失的归因一致性。

## 遗留

无独立的遗留问题。#288（双运行时实例）仍 open，是 ASan 宿主侧复现所缺的
环境性前置条件；本单了结不依赖 #288 的了结。
