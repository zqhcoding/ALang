# tofix_issue_109: Windows 单 worker 让出重派发顺序与 POSIX 分歧（ready/done vs suspended）

- **根因**: 裸 `yield` 停泊的协程与时间片预算抢占停泊的协程共享 `CORO_SUSPENDED`
  状态，legacy 轮转（readyQueue_ round-robin）对两者不加区分地重派发。当 main 的切片
  在语句中途被 2ms 墙钟预算打断（Windows 上 `print` 走控制台加上进程启动，使 main
  首切片稳定超预算；macOS 偶发），被打断后的那一轮轮转 pass 先派发了 yield 停泊的子
  协程；随后 main 让出（`yield`）后的又一轮 pass 又把该子协程推过它自己的 yield 直到
  完成。main 恢复执行断言时读到的是 `done` 而非 `suspended`。也就是说，SPEC 13.8 的
  "parked-at-yield" 确定性观察被墙钟抢占的轮转推进破坏：抢占与协作让出在轮转资格上
  没有区分。
  排查注记：issue 单中 `--code` 探针（`yield print(c.state)`）实际是
  `yield (print(...))` 的解析形态，print 先于 yield 执行，两平台输出同形，不构成分歧
  证据；真凭据是 test_co_block 的确定性红（Windows 3/3，macOS 常态通过、冷缓存偶发
  红）。
- **修复**: `HeapFrame::yieldParked` 标记，只在 InstYield（用户级裸 yield 语句）处置位
  （不能复用 `coroYieldRequested_`：native 停泊 teardown 路径同样置位该标志，post-native
  竞态窗口会让机械让出被误标，曾导致 test_co_mn_native_yield_race 轮转饥饿）；
  RunCoroSlice 入口清除该标记。调度器记录 main 切片是否以其自身 yield 结束
  （`VM::mainSliceEndedByYield_`），只在紧跟 main 自身 yield 的那一轮 pass 跳过 yield
  停泊协程；其余 pass（park 后、抢占后、嵌套泵）照常派发，以此保证 yield-loop 工作者
  推进（test_waitgroup）、废弃协程帧保持可回收（mem_coro_abandon 29/29）、抢占切片保持
  轮转资格（test_co_slice_fairness）。
- **验证**:
  - Windows 实机（<checkout>，MSVC）：`AL_CO_MAXPROCS=1` 下 test_co_block 修复前 3/3 确定性红
    （"got done"）→ 修复后 10/10 PASS；test_co_state_matrix、test_waitgroup 转绿。
  - macOS：co_block 单 worker 30/30、单 worker+stress 50/50、并行模式通过；四模式协程类目矩阵回到
    既有环境性失败集（18 = 与基线一致，全部为 stdin/.expected/interactive 类 harness 依赖项）。
  - 中途方案回退记录：曾尝试"抢占后跳过轮转"（饿死 READY 协程，test_co_state_matrix 自旋挂死）与
    "yield 停泊绝对跳过轮转"（废弃协程永不复跑，mem_suite coro_abandon 真实回归），均经基线对照否决后
    收敛为本方案。
  - 全量套件（tests/run.sh，59e4a74a+35aa2918）：主套件 1053/1053、stress 轮 1039/1039、SPEC 379/379 ×2、
    ut 203/203、mem_suite 29/29，0 失败。
- **状态**: resolved（2026-09-30 审计方验收通过）

## 审计方验收（2026-09-29/30，macOS + Windows 实机）

- `test_co_block.al` 单 worker 修复前确定性 FAIL → 3/3 PASS；`test_co_state_matrix.al` 单 worker 全过；
  多行探针 `yield` 后 `suspended` 确定性成立（单行 `yield return 42` 为解析歧义伪影，已记录）。
- Windows 实机三守卫转绿（2026-09-29）。yieldParked 语义后来由 `48228524` 重新定义
  （所有权规则），其回归影响见 issue_114。
- **状态: resolved**
