# tofix_issue_198 — GC safepoint 滞留执行器：诊断精确化 + 注册式原生等待点（红方处置）

- **状态**: tofix（第一阶段落树待验收；第二阶段实施中，见文末进度）
- **处置日期**: 2026-10-24（第一阶段修复落树 2026-10-22）
- **修复提交（第一阶段）**: `0d01e24e`（fix(vm): name the safepoint barrier straggler
  in the watchdog dump）

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §13.6 / §24.4（GC 屏障与 watchdog）：safepoint 屏障
  quorum = `safepointCount == totalWorkers && poolArrived == poolMembers`；sysmon
  对卡住的 quorum 打印 `sysmon: GC safepoint unreached ... -> preempt broadcast`
  并做 SIGURG 抢占升级——设计预期是抢占让滞留执行器在下一个 cadence 点到达。
- §24.7（实现调优面）：watchdog 超时、抢占阈值为可调观测面。

## 根因（分面）

1. **worker 滞留面（本单主体）**：执行器陷入长原生调用（GcGuard 区域内）时
   SIGURG 无法使其到达任何 cadence 点——preempt broadcast 对该形态结构性无效；
   quorum 永不达成，VM 线程停在屏障 cv_wait，心跳停摆，watchdog abort 是唯一
   恢复手段（下游 tide 09:55 形态：`gcRequested_=1 collecting_=0
   safepointCount_=9 totalWorkers_=10`，1 个 worker 从未到达）。
2. **诊断缺口（第一阶段所修）**：watchdog 转储的 worker 原生栈 section 只遍历
   `mnThreads_`（std::thread 回退容器）——pthread 主路径（`mnPthreadWorkers_`）
   下整个 section 被跳过，滞留者调用点无法指认；且心跳停摆理由字段混淆
   （barrier 卡死与一般性 wedge 同文案）。
3. **idle-main 面（GC 批次会话发现并闭环，与本单同族）**：主协程 sleep timer
   的 CoroUnblock 被停车 teardown 竞窗拒绝 → 主协程搁浅（quorum 9/10 永久）。
   由 `23eb029b` 守卫（tests/eventloop/test_eventloop_mn_idle_gc.al）复现、
   issue_200 立案、`21b337e7` 闭环（teardown-deferred wake）；屏障等待自身已
   为有界 `wait_for(250ms)` + 重入队自愈（scheduler.cc）。

## 第一阶段修复（`0d01e24e`）

- **理由精确化**（lang/c/vm/sysmon.cc `RunHangChecks`）：心跳停摆且
  `gcRequested_ && !collecting_ && safepointCount_ < totalWorkers_` 时，dump
  理由输出 `GC safepoint barrier straggler: quorum X/Y ...`，不再伪装成一般性
  wedge。
- **worker 栈补全**（`DumpAndAbort`）：worker 原生栈 section 同时遍历
  `mnThreads_` 与 `mnPthreadWorkers_` 两个容器。
- **确定性注入钩子**：`AL_VM_STRAGGLER_SIM_MS`（lang/c/vm/core/mn/scheduler.cc，
  env 门控零开销）——首个 worker 在屏障到达点之后停睡指定时长，确定性构造
  滞留者形态。
- **守卫**：`tests/coroutine/test_co_safepoint_straggler_watchdog.al`（+.env 钉
  `AL_CO_MAXPROCS=4`/`AL_VM_WATCHDOG_TIMEOUT=2`/`AL_VM_STRAGGLER_SIM_MS=9000`）——
  子进程 4 worker + 注入滞留 + 主协程分配风暴，断言 dump 含精确理由与 worker
  栈段；3 秒内 dump+abort。守卫有牙（观测：无钩子时子进程正常完成 → 断言失败）。

## 前提订正（重要，防后人按错误方向实施）

初版本单的"中期修复方向"提出 **GcGuard 豁免协议**（守卫区内线程计入豁免集、
`arrived + guardExempted == totalWorkers` 放行收集）。**该方向不健全，retired**：

- `GcGuard` 真实语义是 `DisableGC/EnableGC`（gc.h "GC re-entrancy guard"）——
  正因为守卫区内的 C++ 代码**会分配/变异堆且持有 mark 不可见的局部 GC 引用**
  才需要它。豁免 GcGuard 线程 = 允许 mark 与容器变异并发（#136 TSan 50 race
  同族 UAF），且其 invisible locals 会被 sweep 判死（dead-object 家族）。
- 现状健全性论证明确依赖"所有 ALang 执行线程都停在屏障上"（gc.h temp-root
  注册表注释）。STW 快照语义是底线，唯一能把"滞留"变成"可证明静默"的位置是
  **阻塞在 syscall 边界上**（阻塞 = 不执行 = 不变异，帧栈稳定可作根遍历）。

## 第二阶段：注册式原生等待点（wait-point）

设计：

```
LangBeginNativeWait()  — 在长阻塞 syscall 前登记：本执行器静默（不变异/不分配），
                         计入 quorum（safepointCount_ + waitPointCount_ ==
                         totalWorkers_）；有 pending 请求时加锁入队并参与唤醒判定
LangEndNativeWait()    — 返回前若 `gcRequested_ || collecting_`，以已计数身份
                         在 gcCv_ 上静默等待本轮完成（封死"End 检查与新请求
                         竞窗"）；finalizer 语境（collecting_ 中调用）透传
```

配套：watchdog 转储行与滞留者理由纳入 `waitPointCount_`；SysmonPoll 的 preempt
广播对 wait-point 停等者跳过；注入变体 `AL_VM_STRAGGLER_SIM_WAIT=1`（滞留走真
原语）；新守卫断言 **wait-point 滞留者在场时收集照常完成、进程存活**。

内联阻塞站点审计结论（按 GC safepoint 风险排序，包装批次 A/B/C）：

| 批次 | 站点 | 形态 |
|---|---|---|
| A（无界高危） | `pty.write`（pty_adapter.cc drain 循环）、`pty.kill/close` waitpid 尾（:97）、fs 文件对象 `read/readBytes/readLine/readLines/write/writeBytes/flush/iter`（fs_adapter.cc 恒内联）、`fs.open` FIFO `open(2)`（:619） | 无界 |
| B | `BlockingWorkQueue::Submit` 饱和内联回退（blocking_queue.cc:87）、`udpSendTo` 内联 getaddrinfo（socket_raw.cc:194）、stdin 同步分支（terminal.cc:202）、`http.staticFile` 整文件内联读（http_adapter.cc:1359） | 有界/无界混合 |
| C（finalizer 语境） | pty/os/http `__finalize` 家族、`os.system/popen` 同步回退、`pty.wait`（~18s 内联排空） | 无界尾/有界 |

包装原则：只包住**纯 syscall 段**（该段无堆操作——fgets 到 C++ 缓冲、write 到
fd 均不触堆），结果构建留在 End 之后；持有 sched_->mu_ 的路径不得进入 wait
point。

## 验证

- 第一阶段：守卫三轮全绿（修复当轮）；2026-10-24 新树复跑全绿（41 提交含屏障
  有界等待与环收集器落地后，注入钩子形态仍确定性触发 dump）。
- 第二阶段：进度与验证记录见下方追加。

## 第二阶段进度（随实施追加）

- [ ] P2 原语 + 计数 + watchdog/sysmon 联动 + 注入变体 + 存活守卫
- [ ] P3 批次 A/B/C 站点包装
- [ ] 全量门禁 + benchmark

## 问题单

`reviews/issues/issue_198_safepoint_quorum_native_call_straggler_20261022.md`。
