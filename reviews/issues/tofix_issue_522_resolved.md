# tofix_issue_522 — exit handler 窗口内 spawn 协程走已拆除的调度器 → SIGSEGV

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-19 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_522_exit_handler_spawn_sched_null_20261219.md`

## 根因

`Run()` 的三类退出路径（正常返回、`exit()`、未捕获异常）都先 `MnShutdownWorkers`
删除调度器再 `RunExitHandlers()`，钩子窗口内 `sched_ == nullptr`。窗口内 `co`
spawn 走 `SpawnCoroFromStack → MnPromote`：懒提升形态下 `mnLazy_/mnParallel_`
都放行后直接 `sched_->mu_` 解引用空指针（实测 SIGSEGV fault addr 0x0，回溯
`MnPromote → mutex::lock`）。SPEC 退出钩子一节原本就承诺「钩子内部可以 `co`
启动协程」，因此按承诺支持，而不是引导性拒绝。

## 修复

1. `MnPromote` 入口加 `sched_ == nullptr` 守卫：调度器已拆除（且未提升过）时
   保持单执行器形态直接返回，懒标志不动，同窗口后续 spawn 同样跳过。窗口内
   子协程经 `EnqueueRunnable` 落主执行器 `readyQueue_`，由 `wait` 的内联泵驱动。
2. 正常完成路径的退出锚释放从 `MnShutdownWorkers` 之前移到 `RunExitHandlers`
   之后（`mainCoro_` 同步置空），与 `exit()`/未捕获异常路径的「处理完钩子再释放」
   对齐；未观察故障路径与致命 panic 路径（`RunFatalPanicExit`）在钩子跑完后同样
   先释放锚再报告/退出，避免 `exit()` 跳过 `~VM` 时锚住的帧滞留。
3. SPEC 中英文退出钩子一节补写窗口语义：钩子窗口在调度器拆除之后运行，窗口内
   spawn 的子协程由主执行器内联驱动（不再提升 M:N 并行），`wait` 正常返回。

## 守卫

`tests/io/test_exit_handler_spawn_scheduler.al`（审计方守卫，未改动）：自子进程
断言 `handler-joined 1`（钩子内 spawn + wait 拿到返回值 1）且无 SIGSEGV。

## 验证记录（macOS arm64，release 构建，2026-12-19）

- 修复前：发现单复现程序 rc=139，`$TMPDIR/alang_crash/` 留有 2 份 SIGSEGV 崩溃
  报告（回溯 MnPromote→mutex::lock，fault addr 0x0）。
- 修复后：守卫直跑 PASS；发现单复现程序输出 `handler got: 1` rc=0；重跑原探针
  不再产生崩溃报告。
- 聚焦回归：`bash tests/run.sh --only io,coroutine` 除三张与本修复无关的独立
  RED 守卫（弱反射、孤儿值取消、walk 搅动滞留）外零失败。
- 平台维度：Windows（原守卫在 MSVC 构建同形态崩溃与否随代码生成差异）与
  Linux 的复跑在修复批次 bundle 验证轮执行。

## 审计方验收记录（2026-12-30）

审计方守卫 `tests/io/test_exit_handler_spawn_scheduler.al`（未被改动）在默认、单 worker、强制并行、stress 四种调度模式下通过（需设置 AL_TEST_BIN 直跑）；`MnPromote` 入口的空调度器守卫读码成立；退出钩子窗口语义在中英文 SPEC 中都有。
