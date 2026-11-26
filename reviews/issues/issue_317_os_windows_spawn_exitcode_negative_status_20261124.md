# Issue #317 — [os/windows·中] os.spawn 的 exited()/exitCode() 把 fail-fast 退出码当「未退出」：负数状态码（0xC0000409）永远观测不到

- **分类**: os 模块 / Windows（spawn 探针 × 退出码符号位）
- **风险**: 中。Windows 上任何以非零状态终止的子进程都会踩中：fail-fast 0xC0000409、
  Access Violation 0xC0000005 这类原始 NTSTATUS 作为 int32 均为负数，`exited()` 对它们
  永远报「未退出」。`WaitForSingleObject` 明明已经观测到句柄置信号、退出码也已缓存，
  `OsSpawnWinExited` 却用 `probed >= 0` 当「已观测」的判据，负数代码被读成 false，
  宿主的轮询循环永远等不到子进程结束。POSIX 侧同形状代码靠「退出码始终非负（128+sig）」
  侥幸正确。
- **日期**: 2026-11-24（修复硬预算终端自挂起之后，safety 门禁复跑仍红，顺着线索排查发现本缺陷）
- **状态**: closed（当日修复）

## 观测行为（实测，Windows 11）

```
父进程 os.spawn(al --permission --timeout-ms=1000 --timeout-hard hot_loop.al)
子进程 ~2s watchdog dump + abort（rc=0xC0000409，start /wait 立即返回）——
父进程 while !p.exited() + sleep(0.02) 轮询 15s 仍看不到退出
（"FAILFAST-EXIT-NEVER-OBSERVED"）。

对照：干净退出子进程（--code "40+2"，rc=0）exited() 立即观测成功。
OS 层 start /wait 同一 fail-fast 子进程立即返回 rc=-1073740791
（= 0xC0000409 的 int32）——句柄信号与退出码在内核层完全正常。
```

## 根因

`OsSpawnWinExited`/`OsSpawnWinExitCode` 把探针返回值（退出码）的符号位当成了
「是否已观测」的判据。Windows 上异常终止的进程，退出码是原始 NTSTATUS
（0xC0000409 = int32 负数）。探针本身正常，已经取回退出码并缓存 `__exited=1`
与负数 `__exitCode`，但调用方用 `probed >= 0` 判断，负数被读成「还在跑」。

## 修复

exited()/exitCode() 改为在探针后读回对象属性：`__exited` 非零即表示已取回，
`exitCode()` 返回缓存的 `__exitCode`（可为负）。POSIX 侧
`OsSpawnExited`/`OsSpawnExitCode` 按同一形状加固：以属性为契约，不依赖退出码
符号位。

## 复现命令

```powershell
# Windows 主机，<checkout> 为仓库根：
cd <checkout>
output\bin\al.exe tests\safety\test_safety_timeout_budget.al
# 修复前：第三臂 30s 断言失败（子进程 2s 已死但父进程看不见）
# 修复后：PASS
```

## 守卫

`tests/safety/test_safety_timeout_budget.al` 第三臂（硬预算 30s 截止轮询
+ 退出码非零断言）在 Windows 上转绿。

## 源码证据

`modules/os/os_adapter_win.cc`（OsSpawnWinExited/OsSpawnWinExitCode 的
`probed >= 0` 判据）、`modules/os/os_adapter.cc`（POSIX 同形状）、
`modules/os/os_adapter_win.cc` SpawnProbeExit（探针本体正常：句柄已置信号、
退出码已缓存）。
