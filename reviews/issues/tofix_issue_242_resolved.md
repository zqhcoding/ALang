# tofix_issue_242: 嵌套图调用 SIGSEGV

- **状态**: tofix（2026-11-03 止血落树，待审计方验收）
- **登记日期**: 2026-11-02
- **关联**: `issue_242_nested_graph_sigsegv_20261102.md`；守卫 `tests/graph/test_graph_nested_reject.al`
- **范围说明**: 本单为止血（编译期拒绝 + 指导性错误）；图上下文传递的完整实现
  留作后续特性任务。默认构建的运行时门（`ENABLE_RUN_TENSOR` opt-in，
  `68a92bbf`）已对图调用给出引导性 RuntimeError；本修复补齐 `-r` 构建下
  的崩溃问题。

## 定案

嵌套图两种形态在 `-r` 构建下直接 SIGSEGV（exit 139）：
`GraphExecutor::RunGraph` 线程代理 lambda 内解引用未初始化的嵌套图上下文
（故障地址 0x4d 量级空槽偏移）。根因是嵌套图上下文从未接线。

## 修复（编译期拒绝，双形态）

`lang/c/compiler/stmt_assign.cc` / `expr_call.cc` + `compiler.h`：

1. **嵌套图定义**：`CompileGraph` 在 `CurrentCode().type == CodeGraph` 时
   报指导性错误（顶层提升为 workaround，SPEC §18.8.4 已标注）；
2. **图体内调用另一图**：`CompileCall` Name 分支在 CodeGraph 内、无同名
   局部遮蔽、目标为已登记图符号（`graphSymbolIndexes_`，CompileGraph
   登记）时报指导性错误（内联/ops 重构为 workaround）；同名局部遮蔽的
   普通调用不受影响。

两处拒绝均为致命编译错误，与图类其他编译约束一致。与运行时无关，
`-r` 与默认构建行为一致。

## 验证

- 守卫（子进程形态，致命编译错误不可 eval 捕获）：嵌套定义/嵌套调用/
  同名局部遮蔽对照三臂全过；
- 既有 `test_graph_basic.al` 的 TestGraphNested 段（定义未调用形态）按新
  契约同步为 SKIP 注记；
- `bash tests/run.sh --only graph --fresh` 双轮全绿。
