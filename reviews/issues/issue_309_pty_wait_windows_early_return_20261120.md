# Issue #309: [pty/Windows·中] pty.wait 提前返回：子进程存活 0.7s 却只等 0.066s 就返回，守卫「wait 必须覆盖子进程生命周期」失败

- **分类**: 原生模块 pty（Windows wait/收尸语义 × 进程生命周期）
- **风险**: **中**。`pty.wait` 在子进程仍存活时提前返回（0.066s，预期
  ≥0.7s）：等待语义被破坏后，依赖 wait 收尾的 Windows 宿主会读到未完成的子
  进程状态（输出截断、退出码竞速）；生命周期契约（§12.3.11 wait 覆盖
  子进程到退出）在 Windows 路径上失效。
- **日期**: 2026-11-20（审计方 Windows 实机验证）
- **状态**: resolved（2026-11-25 并入 #319：wait 生命周期按 fixture 可移植性定性）

## 观测行为（实测，Windows 实机，Win11/MSVC release，HEAD `4f6573c71`）

```text
tests/pty/test_pty_wait_coro.al:41: AssertionError: wait must cover the
child lifetime, elapsed 0.065767799969762564
```

- Windows 主机聚焦套件三轮全部失败（稳定失败集成员）；
- macOS 同一守卫 rc=0。

## 根因方向

Windows PtyWait（或其 ConPTY 收尸路径）把"子进程退出"判定提前了。嫌疑有二。
其一，ConPTY session 关闭触发的伪退出信号：ConPTY 在 master 关闭时会
terminate 子进程树，如果测试驱动先关 master，wait 捕获到的就是 ConPTY 关闭，
而不是子进程退出。其二，WaitForSingleObject 句柄错配，等了 pipe 而不是
process 句柄。与 #133（conpty DA1 输入死锁）属同一族平台时序问题。

## 复现命令

```powershell
# Windows 主机：output\bin\al tests\pty\test_pty_wait_coro.al   # rc=1
# macOS：output/bin/al tests/pty/test_pty_wait_coro.al  # rc=0
```

## 复现测试用例

`tests/pty/test_pty_wait_coro.al`（即既有守卫用例本身）。

## SPEC 引用

SPEC §12.3.11（pty 生命周期/wait 语义）。

## 源码证据

`modules/pty/pty_adapter.cc` PtyWait Windows 支路（提前返回的具体位置待开发方做
行级定位）。
