# Issue #56: 故障协程可见性三形态不一致——.result 幂等性缺失、可捕性竞速、无故障态标识

- **日期**: 2026-09-13
- **状态**: resolved（2026-09-15 蓝军验收通过；见 `tofix_issue_56_resolved.md`）
- **严重度**: 中
- **类别**: VM 正确性（协程异常传播契约）
- **发现途径**: 阶段 5 作用域/函数/控制流专项，实现审计假设 P0-6 + SPEC §13 歧义 A9

## 现象（三形态）

**(a) `.result` 非幂等**：故障协程的第一次 `.result` 可捕获重抛；第二次 `.result`
不重抛，而是返回**原始异常值**：

```
c = co Boom()          # Boom 抛 "kaboom"
try { c.result } catch e { }   # 第 1 次：RuntimeError "unhandled exception in coroutine: kaboom"（可捕获）
try { c.result } catch e { }   # 第 2 次：不进 catch，表达式值 = "kaboom"（原始 str）
```

**(b) 可捕性取决于竞速**：若 main 在 `.result` 之前让出（sleep/yield/任意切片边界），
故障在调度点直接**杀死整个进程**（Go-panic 式），`.result` 永远没有捕获机会：

```
c = co BoomQuiet()
time.sleep(0.2)        # 协程在此期间失败
# 实测：进程 rc=1 致命，报错位置为协程内 throw 点
```

**(c) 无故障态**：`.state` 只有 ready/running/suspended/waiting/done，故障协程与
正常完成协程同为 `"done"`，`.done == true`——调用方无法在不触发 `.result` 的前提
下区分两者。

## 根因

- (a) `lang/c/vm/vm.cc:11825-11831` 附近（`.result` 属性路径）：`coroHf->state !=
  CORO_DONE` 走 `RunCoroUntilDone`（会重抛），**已 DONE** 则直接 `result =
  coroHf->result`——存储的是原始异常值槽，无重抛逻辑；
- (b) `lang/c/vm/vm.cc:16092-16117` 附近（RunCoroSlice 调度点）：无人等待的故障
  重抛 `RuntimeError("unhandled exception in coroutine: ...")` 进 main 上下文；
- (c) 状态枚举无 FAILED 值（vm.h CORO_*）。

## SPEC 引用

- §13.6 异常传播：只定义「协程内抛出的异常传播到 `.result` 等待者」+ `.result`
  可捕获示例；(b)(c) 属 SPEC 未定义（歧义 A9）；(a) 的两次访问行为不一致无任何
  文档支撑。

## 复现测试用例

- `tests/coroutine/test_coro_fault_result_idempotency.al`（当前 FAIL：第二次 `.result`
  断言重抛触发——守卫钉「幂等重抛」期望终态）
- `tests/coroutine/test_coro_fault_unobserved_fatal.al` + `.expected`（钉 (b) 现状
  「无人观察=进程死亡、携带原始错误」，守卫当前 PASS；若定案改变语义则随 tofix
  同步）

## 风险等级与危害

中。错误处理代码写 `try { c.result } catch` 的作者会假设可重入/幂等；(b) 使
「fire-and-forget + 事后统一处理」的编程模式不可用；(c) 使监控/重试逻辑无法免触发
地识别故障。

## 定案建议（供所有者裁决）

1. (a) 应修：DONE 且携带异常值的 `.result` 重抛（幂等），属实现自洽性修复，
   SPEC 无需改动；
2. (b) 建议维持「无人观察=进程终止」的 Go 式语义（简单、可预期），但在 §13.6
   增补一段明文：「异常若在有人 `.result` 前于调度点浮出，进程终止并携带原始
   错误」；备选方案（故障缓存到 `.result`/程序退出才上报）复杂度高，不建议；
3. (c) 建议不增加 FAILED 状态值（保持五态），在 §13.2.3 注明「故障协程表现为
   done，异常值经 .result 传递」。
