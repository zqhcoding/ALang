# tofix Issue #23: dict[K, V] 参数化校验（键/值类型推断 + matches Dict 分支）

- **开发方修复**：2026-09-11
- **对应 issue**：`issue_23_dict_param_validation_20260910.md`（中，spec-first：SPEC §18.4 已声明目标态）
- **状态**：tofix（待审计方验收）

## 修复内容（compiler.cc，~45 行推断实现）

1. `InferTypeFromExpr` 的 `ExprType_Dict` 分支：遍历 `keys[]`/`values[]` 推断，得到 `params = [keyType, valType]`；同型→具体类型，混型→通配（空字典 params 为空）。
2. `matches()` 容器参数块纳入 Dict：`params[0]↔paramTypes[0]`（键）、`params[1]↔paramTypes[1]`（值）；单参数注解（`dict[str]`）仅校验键。
3. 消息构造器经 `ParamKindsString()` 输出 `dict[str, int]` 形态。

## 行为变化（探针验证）

- `d : dict[str, int] = {1: "a"}` → 编译错误 `expected 'dict[str, int]' but inferred 'dict[int, str]'`（原 exit 0）
- `d : dict[str, int] = {"k": 1}` → 通过
- `d : dict[str, int] = {}` → 通过（空字面量规则）
- `d : dict[str] = [1, 2]` → 编译错误（基础类型不匹配，原有行为）

## 验证记录（macOS arm64 / Apple M4，2026-09-11）

1. 守卫 `tests/type_annot/test_dict_param_validation.al` 转正（原为 exit 1 + `type mismatch for variable`）。
2. `tests/basic/test_type_param_annot.al`、`tests/type_annot/test_parametric_matrix.al` 正向无回归。
3. 全量套件的失败记录与修复前一致（仅剩各待修守卫 + io 遗留）。
