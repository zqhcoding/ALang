# tofix_issue_607 — arm64 属性存储重做桩的分支修补改用字节偏移（#607）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-31 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_607_arm64_attr_redo_null_branch_unit_20261231.md`

## 修复内容

`lang/c/jit/trace_compiler_arm64.cc` 的 `EmitAttrRedoStubs`：空接收者分支的修补目标由指令计数改为 `emitter_.CurrentOffset()`。

## 守卫

`tests/jit` 类目（回归覆盖）；该分支没有可达的确定性触发路径。

## 验证记录（2026-12-31）

- macOS arm64：`tests/jit` 类目四轮通过。

## 审计方验收记录（2027-01-02）

修复经代码审读确认：arm64 属性存储重做桩的空接收者分支按 `emitter_.CurrentOffset()` 修补跳转目标。`tests/jit` 类目在 macOS
arm64 的全部套件轮次通过。该分支没有可达的确定性触发路径，按类目回归覆盖验收。
