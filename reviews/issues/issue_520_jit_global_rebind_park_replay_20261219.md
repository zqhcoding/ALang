# Issue #520: [jit·高] 跨协程全局重绑：park 恢复路径多消费一次旧值

- 类别：JIT 正确性
- 风险：高（确定性错值，非调度噪声）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-19 开发方修复完成，待审计方验收；修复记录见 reviews/issues/tofix_issue_520.md）

## 现象（实测，双模式对照，各 3/3 稳定，差值恒 +7.0）

```al
gVal = 7
chA = channel(0)
chB = channel(0)
function Flipper() {
    chA.recv()
    extern gVal
    gVal = 1.5
    chB.send(1)
}
function coroGlobalLoop(n) {
    total = 0.0
    i = 0
    while i < n {
        total = total + gVal
        if i == 1500 { chA.send(1); chB.recv() }
        i += 1
    }
    return total
}
flipper = co Flipper()
t = coroGlobalLoop(3000)
```

- 解释器：`total=12755.5`（= 1501×7 + 1499×1.5）。
- JIT：`total=12762.5`（恰好多 7.0 = park 恢复把已提交的 `total = total + gVal` 带旧值重执行一次）。

同协程 `extern gVal; gVal = 1.5` 重绑形状 PASS——缺陷特定于"编译 trace 内 park、另一协程帧重绑全局"的恢复路径。

## 复现测试用例

`tests/jit/test_jit_global_rebind_across_park.al`（守卫已写入仓库，当前 RED：`rebind replay skewed the total: 12762.5`）。

## SPEC 引用

§22.6（JIT 等价性）；§14.5（跨协程共享状态的重绑可见性）。

## 源码证据

`lang/c/jit/jit_runtime.cc` 全局加载守卫的 park 恢复重放点：恢复 pc 回退到含全局读的加法之前，未与 #369 家族的"重放已提交副作用"纪律对齐。

## 影响

生产者/消费者经全局变量传递状态、主循环在 trace 内 park 的程序在 JIT 下数值漂移；每次 park 恰差一次旧值读取，可用固定差值复现，非偶发。

## 修复方向

park/恢复的 resume pc 落点须跳过已提交的融合加法（与 #368 park 面修复同源）；或全局重绑在 trace 侧以 guard + 重录消化（现有 GUARD_LOAD_GLOBAL 失配应 side-exit 而非重放）。
