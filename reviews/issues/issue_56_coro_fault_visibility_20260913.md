# Issue #56: 出故障的协程在三种形态下的可见性不一致：.result 不幂等、能否捕获取决于时序竞争、没有故障状态标识

- **日期**: 2026-09-13
- **状态**: resolved（2026-09-15 审计方验收通过；见 `tofix_issue_56_resolved.md`）
- **严重度**: 中
- **类别**: VM 正确性（协程异常传播契约）
- **发现途径**: 阶段 5 作用域/函数/控制流专项，实现审计假设 P0-6 + SPEC §13 歧义 A9

## 现象（三形态）

(a) `.result` 不幂等：故障协程第一次 `.result` 会重抛可捕获的异常；第二次 `.result`
不再重抛，而是直接返回原始异常值：

```
c = co Boom()          # Boom 抛 "kaboom"
try { c.result } catch e { }   # 第 1 次：RuntimeError "unhandled exception in coroutine: kaboom"（可捕获）
try { c.result } catch e { }   # 第 2 次：不进 catch，表达式值 = "kaboom"（原始 str）
```

(b) 能否捕获取决于时序竞争：如果 main 在调用 `.result` 之前先让出（sleep/yield 或任意
切片边界），故障会在调度点直接终止整个进程（Go 的 panic 风格），`.result` 永远等不到
捕获机会：

```
c = co BoomQuiet()
time.sleep(0.2)        # 协程在此期间失败
# 实测：进程 rc=1 致命，报错位置为协程内 throw 点
```

(c) 没有故障状态：`.state` 只有 ready/running/suspended/waiting/done 五种取值，
故障协程和正常完成的协程都显示 `"done"`，`.done == true`。调用方不触发 `.result`
就区分不出这两者。

## 根因

- (a) `lang/c/vm/vm.cc:11825-11831` 附近（`.result` 属性路径）：`coroHf->state !=
  CORO_DONE` 时走 `RunCoroUntilDone`，会重抛；协程已经 DONE 时就直接取 `result =
  coroHf->result`，那里存的是原始异常值的槽，没有重抛逻辑；
- (b) `lang/c/vm/vm.cc:16092-16117` 附近（RunCoroSlice 调度点）：没有人等待的故障会
  重抛 `RuntimeError("unhandled exception in coroutine: ...")`，抛进 main 上下文；
- (c) 状态枚举里没有 FAILED 这个值（vm.h 的 CORO_*）。

## SPEC 引用

- §13.6 异常传播：只定义了「协程内抛出的异常传播到 `.result` 等待者」，并给了 `.result`
  可捕获的示例。(b) 和 (c) 是 SPEC 没有定义的情况（歧义 A9）。(a) 里两次访问行为不一致，
  没有任何文档支持。

## 复现测试用例

- `tests/coroutine/test_coro_fault_result_idempotency.al`（当前 FAIL：断言第二次 `.result`
  也会重抛。守卫用例固定的期望终态就是「重抛且幂等」）
- `tests/coroutine/test_coro_fault_unobserved_fatal.al` + `.expected`（固定住 (b) 的现状：
  「没有人观察就等于进程死亡，并携带原始错误」。守卫当前 PASS；如果定案改变语义，
  就随 tofix 一起更新）

## 风险等级与危害

中。写 `try { c.result } catch` 这类错误处理代码的人会假设它可以重入、幂等。(b) 让
「fire-and-forget（发出后不等结果）、事后再统一处理」这种写法用不了；(c) 让监控和重试逻辑不读取
.result 就识别不出故障。

## 定案建议（供所有者裁决）

1. (a) 应该修：DONE 且携带异常值时，`.result` 要重抛（幂等）。这属于实现自身的自洽性
   修复，SPEC 不需要改动；
2. (b) 建议维持「无人观察就等于进程终止」的 Go 式语义（简单、可预期），但在 §13.6
   增补一段明文：「异常若在有人 `.result` 前于调度点浮出，进程终止并携带原始
   错误」。备选方案（把故障缓存到 `.result`，或者到程序退出才上报）复杂度太高，
   不建议；
3. (c) 建议不增加 FAILED 状态值（保持五态），在 §13.2.3 注明「故障协程表现为
   done，异常值经 .result 传递」。
