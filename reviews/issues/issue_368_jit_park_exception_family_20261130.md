# Issue #368: [jit·高] trace 内 park 帧状态破坏；异常重放双份副作用；fallback 调用丢默认参数

- **分类**: JIT（trace 与协程/异常交互）
- **风险**: 高（挂起协程的恢复点写进错误帧；异常路径副作用翻倍；缺省调用在 JIT 下 NameError）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P1 批次）

## 现象

1. 嵌套 ALang 调用内发生 park（`coroYieldRequested_`）时 `CallFunctionAndReturn` 返回 void 且 callee 帧仍压栈、pc 已回卷；JIT 助手上报成功，编译代码继续把 void 位存进目标——trace 不检查该标志（`JitTickShouldYield` 只查 gcPending/preempt/deadline）。trace 最终经副作用退出时把恢复 pc 写进 `E().frame_`（此刻是 callee 帧），park 调用的重派发点丢失。
2. fallback 方法调用 `catch (...) { *status = 1; }` 吞异常，side exit 从 startPc 重放解释器调用：callee 已提交的副作用（append/计数/打印）执行两次。
3. fallback 调用只按实参数组装配参数，不填 `argDefaults`（解释器路径填）→ 缺省调用在 JIT 下读未初始化参数报 NameError。

## 影响

热循环内调用"会 park 的方法 / 会抛的方法 / 有默认参数的方法"三个常见形状全部错误。

## 修复方向

JIT 检测 `coroYieldRequested_` 立即放弃 trace 回解释器（安全重派发）；异常路径 side exit 到安全恢复点（SafeResumePc）而非 startPc；fallback 装配补默认值。守卫：trace 内 mutex 竞争 park、trace 内抛异常方法（副作用计数恰好一次）、缺省方法热循环。
