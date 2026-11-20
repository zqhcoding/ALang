# tofix_issue_299 — 退出收尾对 stdout resume state 的 invalid free（已闭环）

- **状态**: resolved（2026-11-20 随 #298 生命周期契约修复闭环）
- **登记日期**: 2026-11-19
- **关联**: `issue_299_vm_teardown_stdout_state_invalid_free_20261119.md`；
  修复 `4e1e77691`；守卫 `tests/pty/test_stdout_cancel_wakeup.al`

## 定案

崩溃点二进制级定锤：`~VM → CleanupCoroNativeContexts+0x54` 的
`delete st`（UUID 一致二进制反汇编，+0x50 `bl __ZdlPv`，非虚表路径）——
对已释放/失效的 `StdoutWriteState` 释放。触发链与 #298 同族：死 waiter
不剪除 + 唤醒被拒绝消费使 cancel 竞争下的 stdout state 所有权账本失衡；
宿主 TUI 应用（frame pipeline worker 协程 + timer 高频 + 退出期渲染写）
的负载形态抵达该窗口。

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

原始触发依赖宿主 11-19 当日工作树（开发中未提交状态，不可复得）；快照
复现尝试未命中。ASan 精确交错报告不可得，定锤依据为崩溃点指令级取证 +
触发链与 #298 的同族性 + 修复后全形态消空的归因一致性。

## 遗留

无独立遗留面。#288（双运行时实例）仍 open，是 ASan 宿主侧复现的环境性
前置；本单闭环不依赖其闭环。
