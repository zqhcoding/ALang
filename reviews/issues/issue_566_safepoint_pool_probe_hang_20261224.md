# 566 — [GC/高] safepoint_pool 单元测试偶发挂死：探针不返回（空闲主机直跑 13 次中 1 次超过 120 秒）

- **分类**: GC（池线程安全点）/ 测试（UT 偶发挂死）
- **风险**: 高（挂死形态；同一个 UT 既是套件守卫也是池安全点协议的探针。偶发率约十三分之一，
  直跑与套件轮都已出现）
- **日期**: 2026-12-24
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-25 开发方修复完成，待审计方验收；根因定位与修复记录见
  `reviews/issues/tofix_issue_566.md`）

## 现象（实测，Linux 主机，树 `a764056c1`，套件外直跑）

套件外按 run.sh 的同一编译线重建 `tests/ut/safepoint_pool` 并直跑：

- 5 次（缓冲输出）：4 次通过（单次 7.3 到 7.4 秒），1 次 120 秒超时被杀（rc=124）。
- 8 次（无缓冲输出复跑）：全部通过。
- 合计 13 次中 1 次挂死；挂死那次的输出文件为空，是 stdout 缓冲未及刷出被 SIGKILL 丢弃，
  无法定位到探针。
- 同日 `a764056c1` 树的 Linux 全量轮主轮中该 UT 也判负（那次同时受 #565 的 10 秒截断影响，
  挂死与超时截断不可区分）。

## 影响与背景

该 UT 驱动池线程安全点协议（单 worker churn、并行 RunFunctionToCompletion 等探针）。挂死
意味着某个探针在等待池回调或屏障，协议存在竞窗。run.ps1 的注释记录过同一 UT 在 Windows 上
曾因屏障活锁被跳过后又复验的历史；#445 修复过 M:N 并行下重复出队者提前释放 runner 帧的问题。
本单是否同族尚未验证。

## 复现命令（Linux 主机）

```
cd <checkout>
# 按套件同线重建（run.sh 的 needs_lang_obj 编译线）后循环直跑，直到出现超时：
for i in 1 2 3 …; do timeout 30 <ut_binary>; done
```

复现率约十三分之一；无缓冲输出（stdbuf -oL）在挂死时保留已打印的探针名。

## 挂死点定位（2026-12-24，无缓冲循环复跑）

无缓冲（stdbuf -oL）循环复跑 7 次后复现：第 7 次 40 秒超时，挂在
`TestPoolMutationDuringMarkSingleWorker` 探针——前一个探针
`TestPoolMutationDuringMarkParallel`（并行 churn 2097ms、45000 次池回调）刚通过，挂死探针
打印出探针名后没有任何输出。合并两次直跑批次：20 次中 2 次挂死（约十分之一），一次挂死
120 秒未自愈。

## 根因定位（2026-12-25，带符号构建 + gdb 随跑随停）

按套件同一编译线重建带符号 UT（`-O2 -g`，代码生成与发布一致），Linux 主机循环直跑并
以"gdb 作为父进程 + SIGINT 中断"取挂死态全线程栈（Yama ptrace_scope=1 不允许附加）。
未修复基线挂死率：无 gdb 直跑 150 次 6 次挂死、gdb 随跑 60 次 3 次挂死（各约 4–5%）。
两份独立挂死栈形态一致（一例并行探针、一例单 worker 探针）：

- 主线程停在屏障等待（`MnEnterSafepointIfRequested` 的 `gcCv_.wait_for`），醒来后在
  重新获取调度器互斥锁 `sched_->mu_` 的路上；
- 一个池线程也在同一 `wait_for` 且**正在运行**（`steady_clock::now()` 处）——它近乎
  持续地持有 `sched_->mu_`；
- 其余池线程分别阻塞在 `PoolQuorumJoin` 与屏障到达点排队取 `sched_->mu_`；
- sysmon 线程阻塞在 GC 提醒的 `SignalAllWorkersPreempt` 取同一把锁。

机制：完成法定人数的池到达把 `quorumReached_` 置位后，其等待谓词也含该旗标，等待立即
返回——该池线程进入"减计数→再加计数→再置旗标"的紧凑循环，除 notify 间隙外全程持有
`sched_->mu_`；本应认领回收的执行线程与随后一切需要该锁的线程（到达/加入的池成员、
sysmon 的 GC 提醒）永久排队。sysmon 被同一把锁卡死后挂死检查不再运行——这就是挂死
120 秒无看门狗中止的原因。与 #445 的修复面（M:N 并行重复出队者的 runner 帧释放）
无关。

## 修复

见 `reviews/issues/tofix_issue_566.md`：池成员的屏障等待谓词不再含 `quorumReached_`
（该旗标只属于必须认领回收的执行线程）；sysmon 的抢占广播改有界加锁（try_lock），
锁被独占时看门狗的挂死检查仍能运行；新增池交接诊断计数并入看门狗转储。

## 验证

macOS（2026-12-25，release 构建）：确定性守卫探针（执行线程停于注册原生等待、池到达
完成法定人数）在修复后确定性通过（连续 5 次 + 套件内通过 + 修复后 100 次直跑零挂死）；
同一守卫在未修复 macOS 构建上通过（该饥饿形态在 libplatform 互斥锁的唤醒交棒下未
显现，字段形态以 Linux glibc 为准，Linux 守卫检出力验证以修复后验证轮补记）。
聚焦回归 `--only coroutine,gc,watchdog,eventloop` 七轮全绿（293×3、195、91 及其余两轮），
safepoint_pool UT 在套件内通过。Linux 与 Windows 以修复后验证轮为准。
