# tofix_issue_566 — safepoint_pool 挂死：池交接自旋饿死执行线程（#566）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-25 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_566_safepoint_pool_probe_hang_20261224.md`

## 根因（带符号挂死栈实测，详见发现单）

GC 安全点屏障的池到达交接存在自旋饿死：完成法定人数的池到达把 `quorumReached_` 置位
后，其屏障等待谓词同样含该旗标，等待立即返回，该池线程进入紧凑的减计数/再加计数循环，
除 notify 间隙外近乎持续持有 `sched_->mu_`。必须认领回收的执行线程（以及之后一切需要
该锁的线程：到达/加入的池成员、sysmon 的 GC 提醒）永久排队；sysmon 被同一把锁卡死后，
挂死检查不再运行，所以挂死 120 秒无看门狗中止、输出也无诊断。

## 修复内容

- `MnEnterSafepointIfRequested`（`lang/c/vm/core/mn/scheduler.cc`）：屏障等待谓词按
  角色区分——池成员只等"本轮完成或调度器关闭"，`quorumReached_` 只属于必须认领回收的
  执行线程。池成员回到 250ms 有界等待的既有自愈路径，交接后锁被释放给执行线程。
- `SignalAllWorkersPreempt`（同文件）：两把锁（`sched_->mu_`、`poolExecMutex_`）改
  try_lock 有界获取——调用方是 sysmon 线程，锁被独占时不得连看门狗一起卡死；错过一轮
  只延迟旗标（GC 提醒每 20ms 重挂、停顿升级每个挂死检查重试）。
- 诊断：新增 VM 级累计计数 `poolHandoffCount_`（池参与方完成法定人数的交接次数，两处
  交接位点自增），看门狗转储行追加 `poolHandoffs=`；新 UT 探针经友元缝读取断言交接
  路径被走到。

## 守卫

`tests/ut/safepoint_pool/test_safepoint_pool.cc` 新增
`TestPoolHandoffWithExecutorInNativeWait`（main 中首先运行）：经
`AL_VM_MAIN_STALL_SIM_MS/WAIT`（注册原生等待形态，一次性）让唯一执行线程停于注册
原生等待，池线程的分配请求一轮并以到达完成法定人数——此时无停车执行线程可认领，池
成员必须睡眠等待执行线程等待结束并由其到达运行回收。修复前该形态在 Linux glibc 下
确定性挂死（执行线程在等待结束时取不到锁），修复后确定性通过；UT 内置 15 秒看门狗
线程把楔死转为 FAIL 而非挂死套件。守卫同时断言交接计数 ≥1（路径走到）与池回调推进。

## 验证记录（2026-12-25）

- macOS（release 构建）：守卫探针连续 5 次通过（交接计数 4）；套件内 safepoint_pool
  UT 通过；修复后 UT 直跑 100 次零挂死（未修复 macOS 构建同守卫通过——该饥饿形态在
  libplatform 互斥锁交棒下未显现，字段形态以 Linux glibc 为准）。
- macOS 聚焦回归：`--only coroutine,gc,watchdog,eventloop` 七轮全绿（293/293 ×3、
  195/195、91/91 及其余两轮），覆盖安全点屏障、M:N 三模式与 GC 压力。
- Linux（修复后 tip `e97b8a70d` 的带符号 UT）：gdb 随跑 80/80 全 PASS（未修复基线
  60 次 3 挂）、直跑 150/150 零挂死（未修复基线 150 次 6 挂）。
- Linux 守卫检出力：仅回退 scheduler.cc（自旋回归、计数器保留）重建后，守卫探针
  确定性判负（看门狗线程 15 秒触发 FAIL "pool quorum handoff wedged the GC
  barrier"，退出码 134）——守卫对修复面有效。

## 审计方验收记录（2026-12-30）

`tests/ut/safepoint_pool` 在 Linux 构建主机上随聚焦套件的 UT 轮通过；守卫检出力的回退验证记录读码成立。Windows 上的 UT 轮待复核。
