# tofix_issue_148: 单 worker 下，没有驱动者的 waitAll 在完成唤醒之后停在 READY，不再被重新驱动

- **根因**（两处叠加；macOS 上被时序掩盖，Windows 上每次都出现）:
  ① 单 worker 运行时 `EnqueueRunnable` 直接推进 readyQueue_，不会去 kick 事件环。
  事件环回调的上下文里（定时器或原生完成事件恢复停泊的协程）做推送时，协调者正
  阻塞在同一个线程的 RunEventLoop 之内，而这个循环只在收到 stop 时才返回，于是被
  唤醒的 READY 帧一直等到下一个无关事件才被处理；
  ② RunCoroUntilDone 的 round-robin 扫描可以唤醒「扫描索引已经越过」的帧
  （FinishCoro 把 result waiter 翻成 READY；清理 DONE 时的 swap-remove 还会
  把条目重新排进队列），接着照常进入阻塞泵。泵把等待目标自己的唤醒事件丢弃之后，
  带着已经是 READY 的目标返回；循环顶部先执行目标切片，断言就在这个目标被重新驱动之前
  跑了（w2 停在 "ready"，AL_CO_MAXPROCS=1 下 5/5 确定性失败）。
- **修复**（`50a13899` + `bfdacb33`，`lang/c/vm/vm.{h,cc}`）:
  ① 新增原子标志 `coordinatorPumping_`，用来标记阻塞泵正在运行的那段窗口（VMBlockingPump 和
  RunCoroUntilDone 里会全程阻塞的 RunEventLoop 置位和复位）。单 worker 的推送路径如果落在这个
  窗口内，就补发一次 `StopEventLoop`（并行运行时的 pendingWakes 路径本来就有同样的 kick）。
  ② 每轮 round-robin 扫描之后，如果队列里还有可调度的 READY 帧（判断条件和扫描用的谓词相同：
  READY 且 !parkTeardown），就用 `continue` 重新扫描，不进泵；只有在没有可调度帧的时候才进泵。
- **验证**: macOS 上单 worker/并行/stress 三种模式各 153/153，跑 3 轮；Windows 构建机实机结果：修复前
  `AL_CO_MAXPROCS=1` 下 5/5 确定性失败，修复后 PASS（并行轮也包含在内）；
  coroutine 类目聚焦回归三种模式 153/153 各 3 轮；Windows 构建机上 coroutine/class/fs/
  string 四类聚焦套件三轮 247+247+153 全部通过。
- **状态**: resolved（2026-10-08，本单由同一人承担红蓝两方角色，全量门禁见 README.md 7.7）
