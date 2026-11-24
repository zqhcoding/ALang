# Issue #309 — [pty/Windows·中] pty.wait 提前返回：子进程存活期 0.7s 仅等 0.066s 即返回，守卫「wait 必须覆盖子进程生命周期」失败

- **分类**: 原生模块 pty（Windows wait/收尸语义 × 进程生命周期）
- **风险**: **中**——`pty.wait` 在子进程仍存活时提前返回（0.066s vs 预期
  ≥0.7s）：等待语义破坏使依赖 wait 收尾的 Windows 宿主读到未完成的子
  进程状态（输出截断、退出码竞速）；生命周期契约（§12.3.11 wait 覆盖
  子进程到退出）在 Windows 臂失效。
- **日期**: 2026-11-20（蓝军 Windows 实机门禁）
- **状态**: open

## 观测行为（实测，Windows 实机（Win11/MSVC release，HEAD `4f6573c71`）

```text
tests/pty/test_pty_wait_coro.al:41: AssertionError: wait must cover the
child lifetime, elapsed 0.065767799969762564
```

- Windows 主机聚焦套件三轮全红（稳定失败集成员）；
- macOS 同守卫 rc=0。

## 根因方向

Windows PtyWait（或其 ConPTY 收尸路径）把「子进程退出」判定提前——嫌疑
面：ConPTY session 关闭触发的伪退出信号（ConPTY 在 master 关闭时会
terminate 子进程树，若测试驱动先关 master，wait 捕获的是 ConPTY 关闭而非
子进程退出）；或 WaitForSingleObject 句柄错配（等了 pipe 而非 process
句柄）。#133（conpty DA1 输入死锁）同族平台面。

## 复现命令

```powershell
# Windows 主机：output\bin\al tests\pty\test_pty_wait_coro.al   # rc=1
# macOS：output/bin/al tests/pty/test_pty_wait_coro.al  # rc=0
```

## 复现测试用例

`tests/pty/test_pty_wait_coro.al`（既有守卫本体）。

## SPEC 引用

SPEC §12.3.11（pty 生命周期/wait 语义）。

## 源码证据

`modules/pty/pty_adapter.cc` PtyWait Windows 支路（提前返回点待红方行级
定位）。
