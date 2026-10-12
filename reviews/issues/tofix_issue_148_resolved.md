# tofix_issue_148 — 单 worker 下无驱动 waitAll 完成唤醒后停在 READY 不被重驱

- **根因**（两处叠加，macOS 时序掩盖、Windows 确定性显形）:
  ① 单 worker 运行时 `EnqueueRunnable` 直推 readyQueue_ 不 kick 事件环——
  事件环回调上下文（定时器/原生完成恢复停泊协程）的推送发生在协调者
  **阻塞于 RunEventLoop 之内**（同线程），该循环只在收到 stop 时返回，
  唤醒的 READY 帧滞留到下一个无关事件；
  ② RunCoroUntilDone 的 round-robin 扫描可唤醒「索引已越过」的帧
  （FinishCoro 把 result waiter 翻 READY；DONE 清理的 swap-remove 还会
  重排队列），随后照常进入阻塞泵——泵吞掉等待目标自身的唤醒事件后
  带着已 READY 的目标返回，循环顶**先跑目标切片**，断言在重驱前执行
  （w2 停在 "ready"，AL_CO_MAXPROCS=1 下 5/5 确定性失败）。
- **修复**（`50a13899` + `bfdacb33`，`lang/c/vm/vm.{h,cc}`）:
  ① 新增 `coordinatorPumping_`（原子）圈定阻塞泵窗口（VMBlockingPump 与
  RunCoroUntilDone 的全阻塞 RunEventLoop 置位/复位）；单 worker 推送路径在
  窗口内补发 `StopEventLoop`（并行运行时 pendingWakes 路径本就有同形 kick）。
  ② 每轮 round-robin 扫描后，若队列中仍存在可调度 READY 帧（同扫描谓词：
  READY && !parkTeardown），`continue` 重扫而非进泵；泵仅在无可调度帧时进入。
- **验证**: macOS 单 worker/并行/stress 三模式 153/153 ×3；**win-host 实机：修复前
  `AL_CO_MAXPROCS=1` 5/5 确定性失败 → 修复后 PASS**（含并行轮）；
  coroutine 类目聚焦回归三模式 153/153 ×3；win-host 聚焦套件 coroutine/class/fs/
  string 三轮 247+247+153 全绿。
- **状态**: resolved（2026-10-08，兼任红蓝，全量门禁见 plan.md 7.7）
