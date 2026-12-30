# tofix_issue_544 — 单执行器形态的调度语义与退出规则（#544）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-21 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_544_mn0_timer_park_starvation_20261219.md`

## 实测更正与根因

1. 切片预算。生产形态下一个切片的指令数没有上限，但每个切片有 2ms 的墙上时间预算
   （`kCoroSliceTimeBudgetMs`）。主协程自旋 50ms 期间，子协程在这个预算到期时得到切片并
   完成；单执行器形态与并行形态的测量结果相同。发现单中"主协程切片无上限"的表述只在
   指令数维度上成立。
2. 饥饿发生在退出时刻。主协程结束后驱动循环直接退出，就绪队列里从未得到切片的子协程
   被丢弃。发现单的复现脚本在单执行器形态下结果随时机变化：主协程的整个轮询循环经常在
   一个 2ms 切片内跑完，子协程从未得到切片，退出时被丢弃。
3. 并行形态对"创建后立即取消、尚未运行"的子协程的处理是照常投递取消；没有人观察它时，
   按未观察故障处理，进程以退出码 1 结束。两种形态在这一点上现在一致。

## 修复内容

- 退出规则。单执行器形态下，主协程结束后，就绪的协程和停在自身裸 `yield` 处的协程按轮转
  继续运行，直到没有可运行的协程。阻塞在 I/O 上的协程保持停泊，挂起的生成器保持挂起。
  实现是 `RunCoroUntilDone` 末尾的退出排空循环；其中的切片按轮转泵的方式运行，故障留在
  句柄上，由 `FinishCoro` 计入未观察故障。
- 环境变量 `AL_CO_EXIT_DRAIN`（默认 `1`）。设为 `0` 时恢复主协程一结束就丢弃就绪协程的
  行为。它只作用于单执行器形态。
- SPEC §14.3 增补单执行器形态的调度语义和退出规则；§19.7 环境变量表增加 `AL_CO_EXIT_DRAIN`；
  `AL_CO_MN` 一行对 single 形态的说明改为指向 §14.3。中英文同步。
- SPEC §14.2.3 的注意事项按实测更正：创建后立即取消时，首个切片把注入推迟到协程体安装
  第一个 `try` 帧之后，函数体开头的 `try` 能捕获该取消。此前的文字与实现及既有守卫
  `tests/coroutine/test_co_cancel_before_first_dispatch.al` 相反。

## 守卫

- `tests/coroutine/test_co_exit_drain.al`（含 `.expected`）：子协程在 main 结束后运行并打印；
  自旋的 main 通过时间预算让出切片。
- `tests/coroutine/test_co_exit_drain_fault.al`：排空期间子协程的故障没有人观察，进程以
  退出码 1 结束。
- `tests/coroutine/test_co_exit_drain_cancel.al`：创建后被取消的子协程在排空时收到取消，
  没有人观察，退出码 1。
- `tests/coroutine/test_co_exit_drain_nodrain.al`（`.env` 设置 `AL_CO_EXIT_DRAIN=0`）：阀门
  关闭时子协程被丢弃。
- `tests/SPEC/14_coroutine/3_scheduling/test_exit_rule.al`：停在 `yield` 处的协程在 main 结束后
  继续运行，挂起的生成器不被推进。
- `tests/coroutine/test_co_wait_chain_native_stack.al` 补充一处收尾。该用例的深层等待链失败后
  会遗留一个已创建的子协程；退出排空运行它时，它继续链条并再次撞上嵌套泵预算，在 main
  返回后形成没有人观察的故障，进程退出码由 0 变为 1。catch 块现在设置终止标志，让遗留的
  子协程在自己的首个切片结束。该用例原有的断言没有改动。

## 验证记录（macOS arm64，release 构建，2026-12-21）

- 修复前，`test_co_exit_drain.al` 在单执行器形态下不输出 `exit-drain-ran`，子协程被丢弃。
- 修复后，上述守卫在单执行器形态和并行形态下的直接运行结果都与各自的 `.expected` 一致；
  `test_co_exit_drain_fault.al` 与 `test_co_exit_drain_cancel.al` 在两种形态下都是退出码 1。
- `test_co_wait_chain_native_stack.al` 在两种形态下都是退出码 0。
- 聚焦套件 `bash tests/run.sh --only coroutine,dict --spec --fresh`：四轮（默认、单执行器、强制并行、压力）中，
dict 类目和 SPEC 套件（456 项）全部通过，coroutine 类目除当时尚未修复的 #525 守卫外全部通过。
#525 修复之后重跑 `bash tests/run.sh --only coroutine --fresh`，四轮各 194 项全部通过。

## 审计方验收记录（2026-12-30）

守卫 `tests/coroutine/test_co_exit_drain{,_fault,_cancel,_nodrain}.al`、`tests/coroutine/test_co_wait_chain_native_stack.al`在四种调度模式下结果符合预期（fault 与 cancel 两张为预期退出码 1 的用例）。
