# tofix Issue #18: set[T] 参数化注解逐元素校验（与 list/dict 对齐）

- **开发方修复**：2026-09-11
- **对应 issue**：`issue_18_set_param_validation_missing_20260910.md`（中，编译期类型校验完整性）
- **状态**：tofix（待审计方验收）

## 修复内容（compiler.cc）

1. `InferTypeFromExpr` 的 `ExprType_Set` 分支：从"仅设 kind"改为**逐元素收集参数类型**（与 List 分支同构）。`set[int]` 注解下的 `{"a"}` 字面量推断出 `set[str]`。
2. `matches()` 容器参数块统一为 List/Set/Dict 三容器：单参数注解（`list[int]`/`set[int]`）的参数施加于**每一个元素**；多参数位置形态按位置对应；空字面量放行。
3. 消息构造器：Set/Dict 的 mismatch 消息输出参数形态（`set[int]`、`dict[str, int]`），经 `ParamKindsString()` 辅助。

## 行为变化（守卫与探针验证）

- `s : set[int] = {"a"}` → 编译错误 `expected 'set[int]' but inferred 'set[str]'`（原 exit 0 静默通过。勘误：单元素集推断 `set[str]`，初稿误写 `set[str, int]`，那是 dict 的键值列形态）
- `s : set[int] = {1, 2}`、`set()` → 正常（勘误：`{}` 是空 dict 非空 set，ALang 无空集字面量，初稿误列 `{}`）
- 混合元素集 → 通配推断，仅与 `set[*]` 兼容（与 #22 的通配规则一致）

## 验证记录（macOS arm64 / Apple M4，2026-09-11）

1. 守卫 `tests/type_annot/test_set_elem_validation.al` 转正（exit 1 + `type mismatch for variable`）。
2. `tests/basic/test_type_param_annot.al` 多参数位置形态 `list[bool, str, int] = [true, "hi", 42]` 保持通过（随逐元素参数重构一并修正）。
3. 全量套件：757 项，失败列表仅剩各待修守卫 + io 遗留项，无新回归。
