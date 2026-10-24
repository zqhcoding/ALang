#198 — [vm/gc] GC safepoint 法定人数被长原生调用执行器卡死：quorum 永不达成 → 心跳停摆 abort（watchdog 唯一恢复手段即杀进程）

- 类别：GC safepoint 屏障（M:N 执行器到达协议）× watchdog
- 风险：高（任一执行器陷入长原生调用 >30s 即全进程被看门狗 abort；正常收集体
  手段缺失，恢复 = 进程死亡）
- 日期：2026-10-22
- 状态：tofix（第一阶段 2026-10-22 `0d01e24e` 落树待验收：watchdog 对 barrier
  卡死形态输出精确理由 `GC safepoint barrier straggler: quorum X/Y ...`；worker
  原生栈转储修复为同时遍历 pthread 主路径与 std::thread 回退两个容器；注入钩子
  `AL_VM_STRAGGLER_SIM_MS` + 守卫 `test_co_safepoint_straggler_watchdog` 全链路
  有牙验证。第二阶段（注册式原生等待点 + 内联阻塞站点包装）实施中，进度见
  `tofix_issue_198.md`。同族 idle-main 面由 GC 批次会话闭环（issue_200））

## SPEC 中预期行为引用

- `A_LANG_SPECIFICATION.md` §13.6 / §24.4（GC 屏障与 watchdog）：safepoint
  屏障 quorum = `safepointCount == totalWorkers && poolArrived == poolMembers`；
  sysmon 对卡住的 quorum 每秒打印
  `sysmon: GC safepoint unreached for N ms -> preempt broadcast` 并做 SIGURG
  抢占升级。设计预期是抢占让滞留执行器在下一个 cadence 点到达，而非永远等不到。
- 违反点：执行器陷入原生调用（GcGuard 区域）时 SIGURG 无法使其到达任何
  cadence 点——preempt broadcast 对该形态无效，quorum 永不达成。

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
  `RunCoroUntilDone → MnEnterSafepointIfRequested`），即 **1 个 worker 从未
  到达**。`collecting_=0`——不是 collect 慢（与 #194 的"collect in-flight
  心跳停摆"不同族），是到达阶段卡死。
- 该 worker 处于 running-slice（phase 4）≥32s：GcGuard 区域内的长原生调用
  （该会话存在 309MB 大文件 fs 读取、pty、http 等长操作）使 SIGURG 抢占
  无法生效——信号处理器执行后线程仍阻塞在 syscall/原生区域内部，永远到不了
  cadence 检查点。
- STALE timer（id=271 逾期 ~28s）为**症状而非原因**：协调者停在屏障上，
  事件循环无法派发任何定时器。
- 同日另一会话（14:27 启动的同应用）退出阶段另有形态：worker 在 shutdown
  drain 中持续跑切片直至队列清空（见 #197），期间 `gcRequested_` 被
  `MnShutdownWorkers` 清弃——未复现本形态，但 barrier 无界等待的本体一致。

## 复现测试用例

- **落盘守卫（worker 滞留面，本单主体）**：
  `tests/coroutine/test_co_safepoint_straggler_watchdog.al`（+ `.env` 钉
  `AL_CO_MAXPROCS=4` / `AL_VM_WATCHDOG_TIMEOUT=2` / `AL_VM_STRAGGLER_SIM_MS=9000`）。
  子进程 4 worker + 注入滞留（`AL_VM_STRAGGLER_SIM_MS` 钩子在屏障到达点之后
  停睡）+ 主协程分配风暴；断言 watchdog dump 含精确理由
  `GC safepoint barrier straggler: quorum ` 与 `=== Worker Thread Native Stacks ===`
  段。**状态：已转绿**（随第一阶段 `0d01e24e`；无钩子时子进程正常完成即断言
  失败——守卫有牙）。
- **同族 idle-main 面（GC 批次会话）**：
  `tests/eventloop/test_eventloop_mn_idle_gc.al`（丢失主协程唤醒形态）——
  已随 issue_200 修复（`21b337e7`）转绿，2026-10-24 复跑确认。
- **第二阶段存活守卫**：wait-point 原语落地后新增
  `tests/coroutine/test_co_safepoint_wait_point_survives.al`（注入滞留走真
  原语，断言收集照常完成、进程存活），见 `tofix_issue_198.md` 进度节。

## 根因方向

1. **GcGuard 期间到达点缺失**：设计允许"GcGuard 延迟到达，仅限该受保护的
   intrinsic 时长"（architecture.md safepoint 节），但没有为超过阈值（如
   >100ms）的 GcGuard 提供任何到达/上报机制；preempt broadcast 对阻塞在
   syscall 内的线程结构性无效。
2. **quorum 无有界退让**：协调者对 barrier 的等待无超时分支——既不能跳过
   滞留者收集（mark 期变异不安全），也没有"滞留者进入 GcGuard 即视为
   不变异安全可豁免"的协议（GcGuard 的定义恰是：守卫期间不执行堆操作，
   理论上具备豁免条件但未实现）。
3. **watchdog 证据不足**：abort 前的转储只含 VM 线程栈与 worker phase 标签，
   不含滞留 worker 的原生栈——无法直接指认滞留调用点（本次只能靠应用侧
   推断）。卡死形态应在 dump 中输出各 worker 原生栈或至少滞留者身份。

## 修复方向（候选）

- ~~中期：GcGuard 豁免协议~~ **retired（前提错误）**：`GcGuard` 的真实语义是
  DisableGC 深度守卫（gc.h "GC re-entrancy guard"）——守卫区内 C++ 代码**会
  分配/变异堆且持有 mark 不可见的局部引用**，并非"守卫期间不执行堆操作"。
  豁免 = mark 与容器变异并发（#136 同族 UAF）+ invisible locals 被 sweep 判死。
  现状健全性依赖"全部执行线程停在屏障上"（gc.h temp-root 注释），不可豁免。
- **第二阶段（ adopted ）：注册式原生等待点**——把"滞留"变成"可证明静默"：
  长阻塞 syscall 边界登记 `BeginNativeWait`（阻塞 = 不执行 = 不变异，计入
  quorum），唤醒返回时 `EndNativeWait` 先静默等待在途收集完成。设计、站点
  审计与批次见 `tofix_issue_198.md`。
- 短期（已落第一阶段）：watchdog 对 barrier 卡死形态输出滞留者指认证据
  （精确理由 + 全 worker 原生栈）；quorum 等待超时 dump 前置。
- 长期：纯计算型长原生调用无法登记等待点——仍以 watchdog abort 兜底，dump
  （第一阶段能力）逐个指认后决定是否分段化。

## 复现命令

```sh
# 形态复现方向（修复验证用）: M:N 模式下一个 worker 协程执行长阻塞原生调用
# （如 fs 读取超大文件 / pty 读无数据），主协程持续制造 GC 压力触发屏障请求。
# 预期（当前缺陷）: ~30s 后 watchdog 以 "VM thread heartbeat stall" abort；
#   转储 safepointCount_ < totalWorkers_ 且 collecting_=0。
# 修复后预期: quorum 按 guard 豁免协议达成，收集正常完成，进程存活。
```
