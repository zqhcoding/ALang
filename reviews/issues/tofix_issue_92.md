# tofix_issue_92 — 并行运行时互查 .result 永久忙等

- **根因**: RunCoroUntilDone 的 worker assist 循环对 CORO_RUNNING 目标无任何分支（不停车不拉取），互查场景双方各看到对方 RUNNING → 双自旋，永远到不了 MnWaitForResult 的 resultPinFor 环检测注册点（检测代码正确但结构性不可达）
- **修复**: assist 循环将 RUNNING 并入停车分支（RUNNING = 他者持有，停车等其完成与 WAITING 同语义）；环检测在注册时必然闭合（后注册者沿 resultPinFor 链命中 self）
- **连带修正**: 环错误沿观察链的回声故障（每个环成员都重抛同一错误）在 unobserved 记账中互相触发误报 deferred fatal——新增链豁免标记（faultExemptUnobserved）：环检测异常与其 ThrowCoroFault 再投递链豁免记账；正常故障记账不变
- **验证**: tests/coroutine/test_result_mutual_cycle.al（互查环可捕获 + 自观察守卫并存，并行/单 worker ×5 全绿）；pcyc 探针 10/10 rc=0
- **验收**: 待蓝军回归
