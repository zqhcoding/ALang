# Issue #298 — [vm/stdout] 协程 cancel × stdout 写竞争下的唤醒搁浅（quiescent wedge）：死 lock waiter 不剪除 + 唤醒被拒绝消费已修，StopEventLoop 闩锁问题仍未修复

- **类目**：vm（协程 × 协作式 stdout × 所有权锁）/ 挂死（watchdog 击杀）
- **风险**：**高**——TUI/多协程写 stdout 的宿主应用在 cancel 竞争下可稳定复现 30s 静默楔死
  （watchdog `quiescent blocking pump` 击杀，SIGABRT）；本 session 以蒸馏用例 10/10 复现。
- **日期**：2026-11-19（以 crash 目录的现场排查记录为引子的蒸馏扫描发现）
- **状态**: resolved（2026-11-20 闭环：两个契约缺口已修 `4e1e77691`，守卫
  `tests/pty/test_stdout_cancel_wakeup.al` 双构建三轮绿；「StopEventLoop 闩锁
  残余问题」经复验为 harness 缺陷假象——驱动的 `pty.poll()` 按退出码语义误用
  （契约：true=运行中，false=已退出，见 `test_pty_lifecycle.al`），29.1s
  "搁浅" 实为驱动在已退出子进程上空转至自身 deadline，子进程侧无挂起）

## 观测行为（实测，release 与 ASan 构建均可复现）

1. 蒸馏形态（pty 慢读背压 + 多 writer churn + cancel）：release 构建下
   `cancel_fast`/`cancel_mixed` 各 5/5 SIGABRT（exit 134），ASan 构建同样楔死；
   watchdog dump 关键态：main WAITING 在 `<:`（retryPc 指向写指令）、
   `stdout watch: flag=0 registered=0 parkedWriters=0`、事件循环无 armed 源、
   死 writer 均 DONE 且 fault 未观察。
2. 机制已确认（两处问题已修复）：
   - `StdoutTeardown` 死亡清理只剪 buffer 注册表与所有权，**不剪
     `stdoutLockWaiters_`**——死于锁等待态的协程留在队列；
   - `WakeNextStdoutWaiter` 弹出队首后**无视 `CoroUnblock` 拒绝返回值**——
     死队首消费掉 release 唤醒，队列后方 waiter 永久 WAITING。
   两者均违反 `FinishCoro` 注释明示的契约（"The dead frame must not hold
   waiter entries in any primitive: a handoff to a dead waiter silently
   loses the value (its wake is rejected)"）。
3. ~~残余问题（未修）~~（2026-11-20 复验撤销）：修复后驱动侧观测到的 ~29s
   "搁浅" 为 harness 缺陷——`pty.poll()` 被按退出码消费，而其契约是运行中
   返回 true；子进程实际早已正常退出（COROTRACE：main `finish-coro
   faulted=0`），驱动在已退出子进程上空转至自身 30s deadline。修正 poll
   语义后全部 cancel 形态 1-2s 干净退出（12/12，无 watchdog 击杀）。

## 影响

- 宿主 TUI 应用（worker 协程 + timer 高频 + 退出路径渲染写）在 cancel 清理
  时可触发 30s 挂死并被 watchdog SIGABRT 击杀；crash 目录当日新增 15+ 同签名
  dump（本 session 蒸馏扫描产物，均已清理）。

## 根因方向（尚未修复）

① `StopEventLoop` 是全局闩锁：drain 回调「writer 完成 → 停循环交还调度器」
   的协议假设停循环后无其它 park 形态依赖循环，而 sleep/stdin/stdout 的后续
   park 仍需循环投递唤醒；
② 调度器侧「唤醒已保证」（timer armed 即信任）的等待路径在闩锁下不成立——
   armed timer 在 stopped 循环上不触发，需对照 stdin 轮询的
   `LangEventLoopResetStop` 前例补齐各 park 形态的 reset；
③ `stdoutBackoffArmed_` 零进度退避与 dismiss 的组合在 registry 清空后有
   「退避 armed → 后续 park 的注册被 `RegisterStdoutWatcherOnLoop` 静默跳过」
   的窗口。

## 复现命令（仓库自足；蒸馏 fixture + pty 驱动，均 ALang）

```bash
# fixture（tests/ 外的临时探针，内容内联于此；AL_FIX_MODE 取 churn/cancel_*）
# setRawMode(true); 4 个 Writer 协程循环写 2KB 块（payload 循环拼接），
# Sleeper 协程 300×20ms sleep 制造 timer churn；
# cancel_fast: sleep 0.08s 后 cancel 全部 writer；
# cancel_mixed: sleep 0.8s 后 cancel 全部 writer；
# 主流程最后 <: "main-exit\n"（不 join）。
# 驱动：pty.spawn(al fixture, 80, 24)，每 30ms 慢读 256B（背压窗口），
# poll 至退出，报告 status 与 stderr。
AL_FIX_MODE=cancel_mixed output/bin/al <fixture.al>    # 修复前：10/10 → 30s 后 watchdog SIGABRT
```

COROTRACE 现场排查：`AL_CO_TRACE=1` 输出 unblock/park 序列（staged/deferred/reject
路径可见）。守卫测试（fixture + driver）已编写并验证 RED（未修复 ASan 二进制
`wedged past budget`）；因上述问题尚未解决暂不入树，待修复后随同一 session 转绿并入
`tests/pty/`（fixture: `stdout_churn_app.al`，driver:
`test_stdout_cancel_wakeup.al`，两文件内容见本 ticket 归档时的配套提交）。

## SPEC 引用

SPEC §16 协程（cancel 契约）；§22.6 原生模块 API 所有权（coroNativeContext
生命周期）。

## 源码证据

- `lang/c/vm/core/mn/scheduler.cc` `VM::StdoutTeardown`（已修：补
  `EraseStdoutLockWaiter`）；
- `lang/c/vm/core/io/stdio.cc` `VM::WakeNextStdoutWaiter`（已修：拒绝后继续
  走队列）、`StdoutWritableCallback`（`StopEventLoop` 与零进度退避分支，尚未
  修复的）、`RegisterStdoutWatcherOnLoop`（`stdoutBackoffArmed_` 静默跳过）；
- `lang/c/vm/core/coro/drive.cc` 调度器泵重入门（stdout/stdin 门控 vs timer
  park 无门控，尚未修复）。
