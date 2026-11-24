# Issue #316 — [vm/windows·高] 硬预算终端（--timeout-hard）在 Windows 上自挂起：VM 线程冻结在栈捕获里，进程永旋无 dump 无终止

- **分类**: VM / Windows 平台（watchdog 栈捕获 × DumpAndAbort 重入守卫）
- **风险**: **高**——能力门控的硬预算承诺「超时进程必须被终止」；Windows 上
  热循环子进程越过 1s 预算 deadline 后既不软报错也不终止，CPU 100% 忙旋
  直至被外部杀死。守卫 test_safety_timeout_budget.al 第三臂 30s 截止断言
  失败；长时间运行会累积孤儿进程（本次 Windows 主机会话留下 3 个）。安全语义上
  等价于 fail-open：宿主以为 --timeout-hard 兜底，实际没有任何终止发生。
- **日期**: 2026-11-24（Windows 基线门禁复跑时抓获）
- **状态**: closed（当日修复，见下）

## 观测行为（实测，Windows 11，5c2c95a7）

```
al --permission --timeout-ms=2000 --timeout-hard safety_child_hot_loop_catch.al
# 30s+ 无输出，进程存活，CPU 忙旋；
# stderr 仅见 stall 看门狗轮次日志：
[sysmon.cc:592 RunHangChecks] watchdog: stall detected (30047 ms without progress) -> async preempt round 1
... round 2 / 3 / 4（此后无更多输出，进程不终止）

对照组（同一命令去掉 --timeout-hard，软预算）：2.03s 干净抛出
BudgetExceededError: wall-clock budget exhausted (--timeout-ms) —— 软路径与
分发节奏完全正常，唯独硬预算终端惰性。

macOS ASan 同命令：rc=134，watchdog dump 正常落盘（终端路径在 POSIX 上完好）。
```

## 根因

硬预算的升级调用链是 VM 线程自己触发的：分发节奏检查（slice.cc 的
runBudgetHit 处理）→ `VM::SysMonAbortRunBudget()` → `SysMon::DumpAndAbort`。
`DumpAndAbort` 里的 `DumpNativeStack` 在 Windows 分支对 VM 线程句柄执行
`SuspendThread`——而此刻调用者就是 VM 线程，等于**自挂起**：调用冻结在
栈捕获处，dump 文件、stderr banner、abort() 全部不会发生。

雪上加霜的是 `DumpAndAbort` 的 re-entry 守卫（`static atomic<bool>
dumping`）：sysmon 线程随后每 500ms 的 stall 升级（4 轮 preempt 耗尽后）
再次调用 `DumpAndAbort` 时被守卫挡成空操作，`abort()` 永远不会发生。
结果 = 进程无限忙旋、无诊断、无终止。三个 Windows 主机孤儿进程（11:25/13:53/
14:03 的硬预算子进程）全部由此解释。

POSIX 侧等价路径走 `pthread_kill(self, SIGUSR1)` 自捕获（信号处理器在
当前线程内跑 backtrace()），无需挂起，所以 macOS 从未复现。

## 修复

`sysmon.cc` 的 Windows `DumpNativeStack` 分支：`Start` 时额外记录 VM 线程
的 Win32 线程 id（`vmWinThreadId_`）；`DumpNativeStack` 发现调用者就是 VM
线程时改走 `RtlCaptureStackBackTrace` + `SymFromAddr` 内联自捕获（无需挂
起），只有外部调用者（sysmon 线程的 hang abort / 按需 dump）才继续走
`SuspendThread` + `StackWalk64` 挂起路径。

## 复现命令

```powershell
# Windows 主机，<checkout> 为仓库根：
cd <checkout>
output\bin\al.exe --permission --timeout-ms=2000 --timeout-hard tests\safety\safety_child_hot_loop_catch.al
# 修复前：30s 后仍存活（守卫 30s 截止断言失败）；修复后：约 2s watchdog dump + abort（rc=134）
output\bin\al.exe --permission --timeout-ms=2000 tests\safety\safety_child_hot_loop.al
# 软预算对照：约 2s 抛 BudgetExceededError（修复前后均正常）
```

## 守卫

`tests/safety/test_safety_timeout_budget.al` 第三臂（硬预算 30s 截止轮询
断言）在 Windows 上从红转绿；同臂在 POSIX 上保持 rc=134 形态。

## 源码证据

`lang/c/vm/sysmon.cc` Windows `DumpNativeStack` 分支（`SuspendThread
(vmThreadHandle_)` 在调用者即 VM 线程时自挂起）；`SysMon::DumpAndAbort`
re-entry 守卫；`lang/c/vm/core/coro/slice.cc` 分发节奏的
`SysMonAbortRunBudget()` 调用点（VM 线程上下文）。
