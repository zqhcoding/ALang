# Issue #519: [jit·高] 编译 trace 内方法调用抛异常时被调方副作用重放一次

- 类别：JIT 正确性
- 风险：高（副作用双份：计数多加、外部调用重发）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-19 开发方修复完成，待审计方验收；修复记录见 reviews/issues/tofix_issue_519.md，守卫期望常量需验收时同步修正）

## 现象（实测，双模式对照，3/3 稳定）

```al
class Bumper {
    count = 0
    function Bump(k) {
        count = count + 1
        if k == 2500 { throw "boom" }
        return count
    }
}
function excLoop(bp, n) {
    j = 0
    while j < n { bp.Bump(j); j += 1 }
    return j
}
b = Bumper()
try { excLoop(b, 5000) } catch e {}
println("count=" + str(b.count))
```

- 解释器：`count=2501`（副作用恰一次）。
- JIT：`count=2502`（抛出调用被重放一次）。AL_JITSTATS：compileOk=1、guardExits=1、evictions=1——异常发生在编译代码的运行时调用回退点。

## 平台矩阵（审计方三平台守卫复跑）

macOS：副作用重放（count=2502）；Linux gcc：SIGSEGV rc=139；Windows MSVC：access violation（rc=0xC0000005）。

## 触发条件

被调方为方法（CALL_METHOD_RUNTIME 回退路径）、抛点在热窗内。局部化变量与普通函数调用形状因循环白名单不编译而天然 PASS——这正是既有守卫漏掉该路径的原因（仓库守卫 `test_jit_fallback_call_yield.al` 的循环不热、compileOk=0，断言全部在解释器路径自证）。

## 复现测试用例

`tests/jit/test_jit_exception_replay_once.al`（守卫已写入仓库，当前 RED：`callee side effects replayed: count=2502`）。

## SPEC 引用

§22.6（JIT 与解释器语义一致性——异常重放不得双份执行副作用）。

## 源码证据

`lang/c/jit/jit_runtime.cc` CALL_METHOD_RUNTIME 回退助手的异常通道：guard-exit 后从调用前 pc 重放，未像 park 路径那样记录"调用已提交"。对应 issue_368 的修复声明"异常重放……以调用后 pc 重抛"与实测不符。

## 影响

热循环内"每迭代调用方法 + 内部抛错"的取消/校验模式产生双份副作用；对幂等性敏感的调用（扣款、计数、外部请求）是数据错误。

## 修复方向

运行时调用回退助手在调用进入前记回复点、异常时按"已进入"处理（重放从调用返回值处恢复），或对该指令形状在录制期禁用异常重放优化、直接走解释器帧。守卫须放在函数帧热循环（≥1021 次回边）。
