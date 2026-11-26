# tofix_issue_182 — TUI 随机永久卡死：stdout 可写 watch 注册/注销竞态使 parked writer 永久搁浅（下游 FreeAccess 复现）

- **类别**: vm / event-loop / stdout 协作写
- **风险**: high（随机触发、无自愈路径；TUI 应用冻结 + 全程烧 CPU；无需特定负载，park/drain 循环量大的会话必然命中概率）
- **日期**: 2026-10-14
- **状态**: resolved（2026-10-14 定位自两次存活现场 + 静态竞态推导；修复：watcher 表为唯一事实源 + dismiss 后补偿复查 + watchdog 增设 stdout watch 健康行；`test_stdout_backpressure_pty_reader` Single-Worker 轮通过、无 WEDGED）

## 现象（实测）

下游 FreeAccess（TUI 应用，`main.al`）在 `<FreeAccess checkout>` 下运行
`output/bin/al main.al`（ASan 构建，HEAD f3e30bc2→dd455899 区间），两次独立会话
随机永久冻结，应用无响应，进程 99%+ CPU：

- 会话 1（pid 258725，15:42 启动）：首个整帧渲染（`BuildFrame: force repaint
  rows=47` 之后）的 `TerminalBackend::WriteOut`（backend.al:371 `<: s`）永不返回，
  15:42:32 冻结至现场排查结束（>8 分钟）。
- 会话 2（pid 263700，15:59 启动）：启动与多轮交互正常（16:03–16:04 大量
  PushOverlay/PopOverlay + 整帧渲染成功），16:04:33 点击「文件 > 退出」触发的
  一次 `WriteOut` 冻结至现场排查结束（>13 分钟）。

两份现场 dump 状态一致：主协程 `WAITING retryPc=1`，
`coroNativeContext`（wrapped `StdoutWriteState`）8–13 分钟不变，位于 readyQueue_
但永不恢复；workers idle-pop-wait；VM 线程在 `RunEventLoop` epoll_wait。

## 关键排除证据（存活进程直接探测）

- fd 1（/dev/pts/1）`TIOCOUTQ=0`（3 次采样 1s 间隔均 0）+ 外部 `poll` 返回
  `POLLOUT`、无 ERR/HUP：**终端侧全程正常消费，写操作随时可完成**，据此排除外部
  背压/流控。park 在「缓冲满」的剩余字节永远无人续写，只能是 **stdout 可写
  watch 不存在或未生效**。
- 定时器派发、协程 spawn/unblock、GC、JIT 重编译均正常运转（churn（反复创建并丢弃
  对象）的证据：worker 栈先后出现 `InstLoadAttr`、`InstNewObject→RunClassInit`、GC
  finalizer→`CoroTag→StringInternTable::Intern` 风暴；/tmp 下 JIT trace .so 每
  分钟重生成）。**唯独 stdout watch 失效**。
- 会话 1 dump1 抓到 GC 轮进行中（`gcRequested_=1 collecting_=1`，worker 1 在
  `VerifySharedFreelists`，ASan 下分钟级），会话 2 全程 `collecting_=0`。GC 非
  根因，CPU 高消耗为下游症状（churn 引发的 GC 压力 + 主线程 pump 空转 +
  spawn/finalizer 风暴）。

## 根因（竞态推导，已被两处代码佐证）

`lang/c/vm/core/io/stdio.cc` 协作式 stdout 的 watch 生命周期：EAGAIN park 时
`stdoutBlockedCoros_` 入队 → post `RegisterStdoutWatcherOnLoop` → `WatchFd(1,
POLLOUT)` + `stdoutWatching_=true`；drain 完成后 `StdoutWatchDismissIfIdle` 在
**stdoutStateMutex_ 锁外** `UnwatchFd(1)` 并清 flag。其安全性依赖注释声明
"posts never run mid-callback"（dismiss 的 UnwatchFd 不会删掉新注册的 watch）。

该声明可被打破：`StdoutOwnershipWait` 的 nested 分支（stdio.cc:1092-1095）在
**worker 线程**上运行 `lang::RunEventLoop + LangEventLoopProcessPosts`，即 posted
回调可在主线程 callback 进行中被并发执行。致命交错：

1. 主线程 `StdoutWritableCallback` 内：drain 完成 → `ReleaseStdoutOwnership` →
   registry 清空 → 锁内置 `stdoutWatching_=false` → **锁外** `UnwatchFd(1)`；
2. 同一瞬间 worker 协程取得刚释放的所有权 → 写满 EAGAIN → park：registry 入队、
   读到 flag=false → post `RegCb`；
3. worker 的 nested pump 执行该 `RegCb` → `WatchFd(1)` 成功、`flag=true`；
4. 主线程的 `UnwatchFd(1)` 此刻才执行：epoll DEL + watcher 表清除，**删掉的正是
   第 3 步刚完成的新注册**；
5. 终态：flag=true、watch 不存在、writer 永久 park、registry 非空，dismiss 因此
   不再运行，flag 永不复位；后续所有 park 见 flag=true 跳过注册，形成**自我维持的
   永久搁浅**。

会话 2 的数据点（大量 park/drain 周期成功后第 N 次才丢）证实这是 churn 中的随机
竞态而非首帧特有。

## 修复（本次提交）

正确性不再依赖时序声明，watcher 表成为唯一事实源：

1. `event_loop.cc/h`：新增 `lang::HasWatcherFd(loop, fd)`（watchersMutex 保护下
   查表）；`LangEventLoopHasWatcherFd` 改为委托。
2. `RegisterStdoutWatcherOnLoop`：早退条件由 flag 改为查表；命中存留注册时顺带
   回同步 flag。
3. `StdoutWatchDismissIfIdle`：`UnwatchFd` 后在 stdoutStateMutex_ 下复查
   registry，如有 writer 落入窗口则重新 `EnsureStdoutWatcher`（注册型早退已查表）
   并回同步 flag、返回 not-idle，泵保活至补注册完成。
4. `EnsureStdoutWatcher`：早退条件改查表。
5. `sysmon.cc` watchdog dump 新增 `stdout watch: flag= registered= parkedWriters=`
   健康行（`VM::StdoutWatchDumpLine`），并在 `parkedWriters>0 && !registered` 时
   标注 `STRANDED`。同类问题今后一条 dump 即可定位（本次现场排查中，该行本可直接
   指认根因）。

锁序核查：新增调用链为 stdoutStateMutex_ → watchersMutex（watcher 派发路径
watchersMutex 持有后释放才回调，无反向嵌套），无死锁。

## 验证

- `bash build.sh -i` 通过（ASan 构建）。
- `tests/run.sh --test tests/io/test_stdout_backpressure_pty_reader.al`：
  Single-Worker 轮 PASS（2m00s，数千次 park/drain/注销/重注册循环，无 WEDGED/
  COLLAPSED）。multi-worker 轮失败为既有泄漏（见下），与本次改动无关。
- 归因对照：`test_co_park_registry_dedup` 的 quiescent-pump 挂死在 stash 本修复
  后复现（无改动同样挂死），属既有 flake，非本修复引入（见 183）。

## 同场观测到的既有问题（另行跟踪）

- `test_co_park_registry_dedup.al`（1M rendezvous）在 dd455899 构建上随机挂死：
  watchdog 报 "quiescent blocking pump"，主协程 RUNNING 空栈、worker 单协程
  running-slice、event loop 无 watch、定时器在位。stash 对照确认与本修复无关。
- ASan multi-worker 轮 `CloneApiForThread`（eval.cc:1014 ← InstCallMethod
  call.cc:1597）3×1920B 泄漏使 leak-gating 判失败；另见 `IntrSync`
  （intrinsics.cc:3091）3×888B。均位于当日（dd455899、47cc3ee6）call.cc/编译器
  改动范围内，待该工作区自查。

## 现场排查备注

两次现场的关键证据（dump、TIOCOUTQ/POLLOUT 探测、线程 CPU 采样）已蒸馏整理进本
工单；原始 `al_watchdog_dump.log` 与 /tmp 证据副本未入库（含宿主路径，已清理）。
