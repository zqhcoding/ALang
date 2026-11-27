#198 — [vm/gc] GC safepoint 法定人数被长原生调用拖住：quorum 始终无法达成，心跳停摆并触发 watchdog abort（唯一恢复手段是杀进程）

- 类别：GC safepoint 屏障（M:N 执行器到达协议）× watchdog
- 风险：高（任一执行器陷入超过 30s 的长原生调用，全进程就会被看门狗 abort。缺少
  正常的收尾手段，所谓恢复等同于进程死亡）
- 日期：2026-10-22
- **状态**: resolved（2026-11-07 审计方验收通过：守卫 test_co_safepoint_straggler_watchdog.al + test_eventloop_mn_idle_gc.al 全绿；native wait point 的包装范围（无界、有界、finalizer 语境、轻量链接）随档案一并复核通过）


## SPEC 中预期行为引用

- `A_LANG_SPECIFICATION.md` §13.6 / §24.4（GC 屏障与 watchdog）：safepoint
  屏障 quorum = `safepointCount == totalWorkers && poolArrived == poolMembers`；
  sysmon 对卡住的 quorum 每秒打印
  `sysmon: GC safepoint unreached for N ms -> preempt broadcast` 并做 SIGURG
  抢占升级。设计预期是抢占能让掉队的执行器在下一个 cadence 点到达，而不是永远等不到。
- 违反点：执行器陷入原生调用（GcGuard 区域）时，SIGURG 无法使其到达任何
  cadence 点。preempt broadcast 对这种形态无效，quorum 始终无法达成。

## 观测行为（实测）

下游 TUI 应用（tide）一次运行于 09:55 被看门狗 abort
（`tide/al_watchdog_dump.log`，关键行内联）：

```
Reason: VM thread heartbeat stall
No VM progress for 32 seconds (last heartbeat: 88100187 ms, now: 88132483 ms)
worker 1..9: phase 4 (running-slice) x7, phase -1 (other) x2
gcRequested_=1 collecting_=0 safepointCount_=9 idleCount_=0 totalWorkers_=10
  poolMembers_=0 poolArrived_=0 collects=2
Timers: id=271 deadlineMs=88104542 nowMs=88132485  <-- STALE (wakeup lost?)
Aborting. Set AL_VM_WATCHDOG=off to disable.
```

- `totalWorkers_=10`（主线程 + 9 worker），`safepointCount_=9`：主线程已到
  （其原生栈停在 `MnEnterSafepointIfRequested` 的 cv_wait 内，
  `RunCoroUntilDone → MnEnterSafepointIfRequested`），即有 1 个 worker 从未
  到达。`collecting_=0`，说明不是 collect 慢，与 #194 的"collect in-flight
  心跳停摆"不属于同一问题族，而是到达阶段卡死。
- 该 worker 处于 running-slice（phase 4）≥32s：GcGuard 区域内的长原生调用
  （该会话存在 309MB 大文件 fs 读取、pty、http 等长操作）使 SIGURG 抢占
  无法生效。信号处理器执行后线程仍阻塞在 syscall/原生区域内部，永远到不了
  cadence 检查点。
- STALE timer（id=271 逾期 ~28s）是症状而非原因：协调者停在屏障上，
  事件循环无法派发任何定时器。
- 同日另一会话（14:27 启动的同应用）退出阶段另有形态：worker 在 shutdown
  drain 中持续跑切片直至队列清空（见 #197），期间 `gcRequested_` 被
  `MnShutdownWorkers` 清弃。本次未复现该形态，但 barrier 无界等待这一本质相同。

## 复现测试用例

- 已入库守卫（worker 掉队场景，本单主体）：
  `tests/coroutine/test_co_safepoint_straggler_watchdog.al`（配套 `.env` 固定设置
  `AL_CO_MAXPROCS=4` / `AL_VM_WATCHDOG_TIMEOUT=2` / `AL_VM_STRAGGLER_SIM_MS=9000`）。
  子进程 4 worker + 注入掉队延迟（`AL_VM_STRAGGLER_SIM_MS` 钩子在屏障到达点之后
  停睡）+ 主协程持续高频分配；断言 watchdog dump 含精确理由
  `GC safepoint barrier straggler: quorum ` 与 `=== Worker Thread Native Stacks ===`
  段。状态：已转绿（随第一阶段提交 `0d01e24e`。无钩子时子进程正常完成，断言随之
  失败，说明守卫能真正拦截回归）。
- 同族的 idle-main 场景（GC 批次会话）：
  `tests/eventloop/test_eventloop_mn_idle_gc.al`（丢失主协程唤醒的形态），
  已随 issue_200 修复（`21b337e7`）转绿，2026-10-24 复跑确认。
- 第二阶段存活守卫：wait-point 原语实现完成后新增
  `tests/coroutine/test_co_safepoint_wait_point_survives.al`（注入掉队延迟走真正的
  wait-point 原语，断言收集照常完成、进程存活），见 `tofix_issue_198.md` 进度节。

## 根因方向

1. GcGuard 期间缺少到达点：设计允许"GcGuard 延迟到达，仅限该受保护的
   intrinsic 时长"（architecture.md safepoint 节），但没有为超过阈值（如
   >100ms）的 GcGuard 提供任何到达/上报机制；preempt broadcast 对阻塞在
   syscall 内的线程结构性无效。
2. quorum 等待没有有界退让：协调者对 barrier 的等待没有超时分支。既不能跳过
   掉队的 worker 直接收集（mark 期变异不安全），也没有"worker 进入 GcGuard
   后即视为不会变异堆、可予豁免"的协议（GcGuard 的定义恰是：守卫期间不执行
   堆操作，理论上具备豁免条件但未实现）。
3. watchdog 证据不足：abort 前的转储只含 VM 线程栈与 worker phase 标签，
   不包含掉队 worker 的原生栈，无法直接定位掉队的调用点（本次只能靠应用侧
   推断）。卡死形态应在 dump 中输出各 worker 原生栈，至少输出掉队者的身份。

## 修复方向（候选）

- ~~中期：GcGuard 豁免协议~~ retired（前提错误）：`GcGuard` 的真实语义是
  DisableGC 深度守卫（gc.h "GC re-entrancy guard"）。守卫区内的 C++ 代码会
  分配和变异堆，并持有对 mark 不可见的局部引用，并不是"守卫期间不执行堆操作"。
  豁免的后果是 mark 与容器变异并发（#136 同族的 UAF），并且 invisible locals
  会被 sweep 判为不可达而回收。
  现状的健全性依赖"全部执行线程停在屏障上"（gc.h temp-root 注释），不可豁免。
- 第二阶段（adopted）：注册式原生等待点。把"掉队"变成"可证明的静默"：
  在长阻塞 syscall 边界登记 `BeginNativeWait`（阻塞期间不执行代码、不变异堆，
  可计入 quorum）；唤醒返回时 `EndNativeWait` 先静默等待在途收集完成。设计、站点
  审计与批次见 `tofix_issue_198.md`。
- 短期（第一阶段已实现）：watchdog 在 barrier 卡死形态的 dump 中输出掉队者证据
  （精确理由 + 全部 worker 原生栈）；quorum 等待超时时先 dump 再 abort。
- 长期：纯计算型的长原生调用无法登记等待点，保底手段仍是 watchdog abort；
  通过 dump（第一阶段能力）逐个定位调用点后，再决定是否将该调用分段。

## 复现命令

```sh
# 形态复现方向（修复验证用）: M:N 模式下一个 worker 协程执行长阻塞原生调用
# （如 fs 读取超大文件 / pty 读无数据），主协程持续制造 GC 压力触发屏障请求。
# 预期（当前缺陷）: ~30s 后 watchdog 以 "VM thread heartbeat stall" abort；
#   转储 safepointCount_ < totalWorkers_ 且 collecting_=0。
# 修复后预期: quorum 按 guard 豁免协议达成，收集正常完成，进程存活。
```
