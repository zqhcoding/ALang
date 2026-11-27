# Issue #109: [协程/中] Windows 单 worker 让出重派发顺序与 POSIX 分歧：观察态 ready/done 而非 suspended

- **分类**: 协程运行时（Windows 单 worker 调度顺序）
- **风险**: **中**（结果正确性不受影响，但 SPEC 13.8 认可的单 worker 确定性观察（suspended）在 Windows 上不成立；co-block 的状态断言在 Windows 上确定性失败）
- **日期**: 2026-09-29
- **状态**: resolved（2026-09-30 审计方验收通过，见 `tofix_issue_109_resolved.md`；根因为抢占停泊与裸 yield 停泊共享
  SUSPENDED 状态且轮转不加区分，墙钟抢占推进了 yield 停泊子协程）

## 现象（实测，Windows 11 / MSVC 构建 / AL_CO_MAXPROCS=1；macOS 同模式 3/3 反证）

1. **命名函数协程**：`c = co W() ; yield ; print(c.state)` —
   macOS 单 worker 输出 `suspended`（main 让出后 worker 先跑至其 yield 停车）；
   **Windows 输出 `ready`**（main 在 worker 获得切片前先恢复；worker 稍后经 `.result` 驱动补跑，最终结果 42 正确）。
2. **co 块（匿名函数协程）**：`tests/coroutine/test_co_block.al` 的单 worker 守卫段
   `yield; assert(g.state == "suspended")` → **确定性失败（3/3）`got done`**——内层块在 main
   一次让出窗口内被派发并越过其裸 yield 直至完成。并行模式下该测试走 result-only 分支通过。
3. macOS（同代码基线）单 worker：test_co_block 3/3 PASS、state 探针输出 `suspended`。

## 影响面

- SPEC §13.8 `suspended` 语义与 §13.3"协作式轮转"顺序：POSIX 单 worker 的确定性观察
  （test_co_state_matrix / test_co_block 的守卫断言所依赖）在 Windows 不成立。
- `tests/coroutine/test_co_block.al` 在 Windows 单 worker 下每一轮都确定性失败（本轮 1045/1047 之一）。

## 根因方向（供开发方参考）

Windows 单 worker 泵的让出重派发顺序：让出者（main）似被放在就绪队列的**观测恢复路径之前**，
且匿名函数协程帧（co-block）存在被连续派发越过 yield 的路径。POSIX 与 Windows 共享调度代码，
差异应来自平台分支（poll/wakeup 路径或队列重排），建议 lldb 式对比两侧
`yield` → `re-enqueue` → `next dispatch` 的队列序。

## 复现

```
set AL_CO_MAXPROCS=1
al --code "function W() { yield return 42 } c = co W() yield print(c.state) r = c.result print(r)"
# Windows: ready / 42   macOS: suspended / 42
al tests/coroutine/test_co_block.al
# Windows 单 worker: AssertionError "co block parked at yield, got done"
```
