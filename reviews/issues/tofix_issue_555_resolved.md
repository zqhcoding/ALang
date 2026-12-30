# tofix_issue_555 — 超参数量 TypeError 携带调用点位置（#555）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-23 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_555_call_arity_too_many_position_20261223.md`

## 根因

普通函数/函数值调用的"实参数超过形参数"TypeError 报头不携带位置：`VM::CallCode`
（`lang/c/vm/core/ops/class_ops.cc`）在 `PushFrame` 切换到被调帧之后取位置辅助函数，
读到被调帧的位置——被调帧尚在函数序言、没有任何已执行语句，行号为 0；错误位置报告器
在行号无效时不渲染 `file:line:col` 前缀与指示符，报头退化为只有文件名。同函数的
"缺少必需参数"分支用了保存的调用者行列，但文件名仍取自切换后的帧（被调帧文件配调用者
行列的混合归属）。

## 修复内容

`VM::CallCode` 在切换帧之前连同文件名一并捕获调用者调用点位置（原有 `callerLineno`/
`callerColStart`/`callerColLen` 之外新增按值捕获的 `callerFileName`）。"实参数超过形参
数"抛出与"缺少必需参数"抛出统一改用捕获值，两支的报头位置统一为完整调用点。报错文案与
栈帧形态不变。共享辅助函数 `ValidateParamTypes` 的参数类型分支由 spawn/generator/尾调用
等多条路径复用、无调用者文件上下文，本次不改。

## 守卫

`tests/error/test_call_arity_too_many_position.al` 与 `.expected`（报告方守卫，未改动）。

## 验证记录（2026-12-23，macOS arm64）

- 复现用例退出码 1，`.expected` 两个模式（`:9:1: TypeError: ...` 与指向调用表达式的
  指示符行）均命中。
- error 类目聚焦套件三种运行模式 96/96 ×3 全绿。

## 审计方验收记录（2026-12-30）

审计方守卫 `tests/error/test_call_arity_too_many_position.al` 退出码 1，输出与 `.expected` 文件一致。
