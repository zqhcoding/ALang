# tofix_issue_100: recover() 在 finally 之外编译期拒绝

- **采纳**: 原设计定案（design/coro_concurrency_plan.md §6.1 编译期检查）+ issue 提案中的优先项
- **修复**: 编译器增加 finallyBodyDepth_ 深度计数（6 处 finally 体编译点：正常落到的块 + return/break/continue 处的内联副本）；三个 LoadIntrin 发射位点（调用快路径、模块符号池、裸名）对非 finally 上下文里的 recover 拒绝并报引导错误
- **SPEC**: §13.6.1 补充边界句（仅 finally 内合法，编译期检查，含裸引用）
- **验证**: tests/exception/test_recover_outside_finally_reject.al + .expected（编译错误 + EXIT_CODE=1）；既有 recover 用例同步（test_panic_recover_basics/test_panic_recover_cancel/SPEC 13.6.3 的 "finally 外 void" 旧断言改为 finally 内 void 语义，并注明编译期拒绝守卫）；合法 finally 形态（消费、无 panic void、嵌套）全部通过
- **验收**: 待审计方回归
