# tofix_issue_198: GC safepoint 滞后执行器：诊断精确化 + 注册式原生等待点（开发方处置）

- **状态**: tofix（第一阶段入库待验收；第二阶段实施中，见文末进度）
- **处置日期**: 2026-10-24（第一阶段修复入库 2026-10-22）
- **修复提交（第一阶段）**: `0d01e24e`（fix(vm): name the safepoint barrier straggler
  in the watchdog dump）

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §13.6 / §24.4（GC 屏障与 watchdog）：safepoint 屏障
  quorum = `safepointCount == totalWorkers && poolArrived == poolMembers`；sysmon
  对卡住的 quorum 打印 `sysmon: GC safepoint unreached ... -> preempt broadcast`
  并做 SIGURG 抢占升级——设计预期是抢占让滞后执行器在下一个 cadence 点到达。
- §24.7（实现调优项）：watchdog 超时、抢占阈值都是可调节的观测参数。

## 根因分类

1. **worker 滞后问题（本单主体）**：执行器陷入长原生调用（GcGuard 区域内）时
   SIGURG 无法使其到达任何 cadence 点——preempt broadcast 对该形态结构性无效；
   quorum 永不达成，VM 线程停在屏障 cv_wait，心跳停摆，watchdog abort 是唯一
   恢复手段（下游 tide 09:55 形态：`gcRequested_=1 collecting_=0
   safepointCount_=9 totalWorkers_=10`，1 个 worker 从未到达）。
2. **诊断缺口（第一阶段所修）**：watchdog 转储的 worker 原生栈 section 只遍历
   `mnThreads_`（std::thread 回退容器）——pthread 主路径（`mnPthreadWorkers_`）
   下整个 section 被跳过，滞后者调用点无法指认；且心跳停摆理由字段混淆
   （barrier 卡死与一般性 wedge 同文案）。
3. **idle-main 场景（在 GC 批次会话中发现并解决，与本单同族）**：主协程 sleep timer
   的 CoroUnblock 被停车 teardown 的竞争窗口拒绝 → 主协程搁浅（quorum 9/10 永久）。
   由 `23eb029b` 守卫（tests/eventloop/test_eventloop_mn_idle_gc.al）复现、
   issue_200 立案、`21b337e7` 解决（teardown-deferred wake）；屏障等待自身已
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
  滞后者形态。
- **守卫**：`tests/coroutine/test_co_safepoint_straggler_watchdog.al`（+.env 钉
  `AL_CO_MAXPROCS=4`/`AL_VM_WATCHDOG_TIMEOUT=2`/`AL_VM_STRAGGLER_SIM_MS=9000`）——
  子进程 4 worker + 注入滞后 + 主协程分配风暴，断言 dump 含精确理由与 worker
  栈段；3 秒内 dump+abort。守卫有牙（观测：无钩子时子进程正常完成 → 断言失败）。

## 前提订正（重要，防后人按错误方向实施）

初版本单的"中期修复方向"提出 **GcGuard 豁免协议**（守卫区内线程计入豁免集、
`arrived + guardExempted == totalWorkers` 放行收集）。**该方向不健全，retired**：

- `GcGuard` 真实语义是 `DisableGC/EnableGC`（gc.h "GC re-entrancy guard"）——
  正因为守卫区内的 C++ 代码**会分配/变异堆且持有 mark 不可见的局部 GC 引用**
  才需要它。豁免 GcGuard 线程 = 允许 mark 与容器变异并发（#136 TSan 50 race
  同族 UAF），且其 invisible locals 会被 sweep 判死（dead-object 家族）。
- 现状健全性论证明确依赖"所有 ALang 执行线程都停在屏障上"（gc.h temp-root
  注册表注释）。STW 快照语义是底线，唯一能把"滞后"变成"可证明静默"的位置是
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

配套：watchdog 转储行与滞后者理由纳入 `waitPointCount_`；SysmonPoll 的 preempt
广播对 wait-point 停等者跳过；注入变体 `AL_VM_STRAGGLER_SIM_WAIT=1`（滞后走真
原语）；新守卫断言 **wait-point 滞后者在场时收集照常完成、进程存活**。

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

## 第二阶段进度（2026-10-24 全部入库）

- [x] P2 原语 + 计数 + watchdog/sysmon 联动 + 注入变体 + 存活守卫
  （`724705c2`）：`BeginNativeWait/EndNativeWait` 经 `LangModuleApi` 尾部追加
  两个函数指针暴露（同树编译、对外向后兼容）；quorum 谓词
  `safepointCount_ + waitPointCount_ == totalWorkers_`；End 以普通执行器身份
  重入屏障排空在途/挂起轮（单 worker 模式依赖该到达才能推进——内联排空会等
  一个无人能跑的收集，死锁实测后修正）；非执行器线程与收集线程自身透传。
  注入变体 `AL_VM_STRAGGLER_SIM_WAIT=1`；存活守卫
  `test_co_safepoint_wait_point_survives`（对照裸 sleep 形态 abort）。
- [x] 无界站点包装（`1f625c78`）：pty.write 排空循环、pty 终止等待段（含
  finalizer 语境）、fs 文件对象 read/readBytes/readLine/readLines/write/
  writeBytes/flush/iter、fs.open FIFO。包装暴露真实交互：sysmon 定向 SIGURG
  抢占打断阻塞 open(2) 且 macOS 不重启 → 假 EINTR 失败——已登记执行器携带
  per-exec 深度、sysmon 跳过，fopen/阻塞 waitpid 对 EINTR 重试。端到端守卫
  `test_fs_fifo_wait_point`（读端 FIFO open 阻塞 × 分配风暴 × 2s watchdog
  预算；单 worker 轮按设计跳过——阻塞 open 会占住唯一执行器）。
- [x] 有界站点包装（`107a557e`）：BlockingWorkQueue 饱和内联回退（每模块
  init 注册钩子对，内联执行用等待点括起——常规 worker 出队在非执行器线程
  上原语自动 no-op 不括）、udpSendTo 内联 getaddrinfo、http.staticFile
  整文件读。
- [x] finalizer 语境站点（`5924e064`）：os.system/popen/popenBytes/sleep 同步
  回退、pty.wait 排空与回收段、finalizer-only pty.read poll——防御性括起
  （collect 中的 finalizer 与非执行器语境下原语 no-op）。
- [x] 轻量构建链接修复（`754d47a3`）：原语改自由函数 + 轻量头
  （`lang/c/vm/native_wait.h`，scheduler.cc 定义 + 友元私有访问）；stdin
  同步分支不加括（到达形态有界：常规文件/EOF 型字符设备即时返回，tty/pipe
  走事件环停车）且该 TU 必须保持无调度器可链接；保留 EINTR 重试（独立缺陷
  面：信号中断截断半行读取）。
- [x] 验证：三守卫（straggler abort 形态 / wait_point 存活形态 / FIFO 端到端）
  三模式轮全绿；fs/http/os/time/coroutine/eventloop/pty/socket 聚焦套件多轮
  全绿；**全量门禁 4 轮 1192+1169+261+41 全绿 0 失败**（含 mem_suite——此前
  单次 FAIL_LEAK 为并发负载下的 RSS 采样伪影，verdict 文本斜率在降仍判增长，
  单跑与门禁复跑均 PASS）；benchmark `--al-only --c-only` 全部正确性 PASS，
  抽样对照最新基线持平或更优（conv_int_str 277/324、gc_pause 160/233、
  dict_get_set 2262/4000、class_instantiate 1127/1477）。

## 问题单

`reviews/issues/issue_198_safepoint_quorum_native_call_straggler_20261022.md`。
