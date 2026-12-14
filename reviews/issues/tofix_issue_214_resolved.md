# tofix_issue_214: Windows ut/safepoint_pool livelock：GC safepoint 抢占通道在 Windows 结构性缺失

- **状态**: tofix（开发方修复已提交入库，待验收）
- **登记日期**: 2026-10-27
- **关联**: #198（原生等待点包装，POSIX 主路径）；间歇型（全量矩阵高负载命中 1 次）

## 根因（静态实证）

`VM::SignalAllWorkersPreempt`（scheduler.cc）整个函数被 `#ifndef _WIN32`
包住，Windows 上抢占广播为空操作。抢占语义是在目标线程上置位 per-thread TLS
标志位（`t_asyncPreempt`），只能由 SIGURG 处理器在该线程内完成；Windows 无信号等价物，
整个抢占路径（watchdog 心跳停摆的 preempt rounds（sysmon.cc 同款 `#ifndef
_WIN32` 门）、GC safepoint nudge 广播、targeted per-exec preempt）在 Windows 全部
死路。UT 的多线程 safepoint 压测形态在 Windows 调度/时序组合下，某执行器一直停在
无法自行到达屏障的状态时，无任何外部通道能令其让出执行 → quorum 永不达成 →
livelock（活锁，967s 单核满转，sysmon 反复广播无效）。

## 修复：抢占通道从"信号递送 TLS 置位"改为"per-executor 原子标志位"

1. `VMExec` 新增 `std::atomic<uint8_t> asyncPreempt_`（relaxed：让出提示，
   唯一读写者是属主线程的 cadence check）。
2. `FlagThreadAsyncPreempt`/`ConsumeThreadAsyncPreempt`（vm.cc）：TLS bool →
   属主 executor 的标志位（`E()` 按 t_exec/execCtx_ 解析，主线程 t_exec 始终
   为空，落到 execCtx_）。SIGURG 处理器路径保持 async-signal-safe（同线程原子写）。
3. `SignalAllWorkersPreempt`（scheduler.cc）：全平台置位 coordinator 默认
   exec + sched_->execs_（含 retired）+ poolExecs_；POSIX 保留 SIGURG ping 仅作
   EINTR 唤醒副效应（#198 包装等待点提前到达 cadence check）。两把锁
   （sched_->mu_ / poolExecMutex_）独立短临界区，无嵌套无锁序约束。
4. sysmon targeted preempt：收集对象 pthread_t → VMExec*，全平台置标志位 +
   POSIX ping（nativeWaitDepth_>0 跳过语义保留：ping 的 EINTR 副效应在裸
   syscall 内有害）；watchdog 心跳停摆的 preempt rounds 移除 `#ifndef _WIN32`
   门（Windows 通道已可用，升级到 dump+abort 前先抢占 kMaxPreemptRounds 轮）。

## harness 侧连带问题（本单连带缺陷）

1. **run.ps1 per-UT 超时**（对齐 run.sh 10s/60s 语义）：`Start-Process -Wait`
   改 `WaitForExit(budget)` + 超时后精准 Stop-Process 单个 PID，verdict 记 TIMEOUT
   （Final Summary 已识别该形态）。原先命中一次即造成 16 分钟以上的验证阻塞，
   现在不再可能。
2. **checkpoint 陈旧判定并入终榜**：Final Summary 聚合 stateDir 全部
   `summary_r*.txt`，上次中断运行（精准 kill 后矩阵续跑）的陈旧 FAIL/PASS
   会混入本次失败清单与"跨轮不一致"节。对齐 run.sh:244 语义：运行开始清空全部
   陈旧 verdict 日志，终榜只采信本次运行（resume checkpoint 文件不动）。

## 测试覆盖（与修复同提交）

`tests/ut/async_preempt/test_async_preempt_flag.cc`（新 UT，needs_lang_obj）：
观测者线程 + VM 主线程自旋切片，三个探针：①标志位消费（置位存活的
coordinator executor 标志位 → 限期内归零，说明 cadence check 真的到达）；②广播投递
（SignalAllWorkersPreempt × 200 轮紧循环中观测到"已置位未消费"的标志位，不依赖
信号，Windows 同判据）；③活性（自旋程序结果正确完成，让出执行不丢进度）。
测试扩展点 `AsyncPreemptTestAccess`（vm.h friend 声明，仅测试构建定义）。

## 验证（已执行，2026-10-28）

- 本地 POSIX：全量套件多轮（抢占改动合入后的各轮全绿）+ 新 UT async_preempt
  3/3；Linux TSan 9 轮判据零 race（#213 批次同树）。
- Windows 实机：fs 聚焦 + UT 段全绿（conpty 经预算标记后在 60s 内过；async_preempt 与
  safepoint_pool 两 UT 在 Windows 上的问题分别另案 #218/#221，run.ps1 SKIP）；PTY
  类别全绿（含 liveness key response）。
- harness 三处实测结论：timed WaitForExit 后 ExitCode 需参数版冲刷 →
  Start-Process 属性跨主机不可靠 → cmd 脚本包装 + ec 文件；UT 流重定向使驱动
  控制台失效时不再连带杀死子进程（ssh 断连场景实测）；per-UT 超时实测拦截 conpty
  超预算形态（预算标记后转绿）。

## 验收追加（2026-10-29 审计方）：harness 侧残留一项——Invoke-Alang 退出码竞态

开发方修复覆盖了 UT 路径（ExitCode cmd 脚本包装），ALang 测试路径
（`Invoke-Alang`）仍带原竞态：带超时 `WaitForExit(ms)` 重载返回 true 后
直接读 `$p.ExitCode`。.NET 该重载不冲刷退出句柄，持续负载（全量矩阵主轮
50m49s）下读到错误值：24 个 rc=0 测试误判 FAIL，state 文件随后记录的落定
退出码全为 0（verdict 判定与记录写入竞争的直接证据）。

审计方修复 `c6001437`：timed wait 后补阻塞 `$p.WaitForExit()`（进程已退出时
立即返回，退出码转稳定），Windows 全量矩阵重跑验证中。

判定保持 tofix：本项完成后 #214 整单进入验收。
