# tofix Issue #22: 混合元素列表按逐元素类型校验（通配推断仅配 `*` 注解）

- **红方修复**：2026-09-11
- **对应 issue**：`issue_22_mixed_wildcard_matches_all_20260910.md`（中，编译期类型校验深度）
- **状态**：tofix（待蓝军验收）

## 修复内容（compiler.cc）

1. `InferTypeFromExpr` 的 List/Set 分支**移除通配坍缩**：混合元素字面量的 params 保留**逐元素具体类型**（如 `[1, "a"]` → params=[Int, String]），不再坍缩为单一 Wildcard。
2. `matches()` 容器参数块按位置逐元素校验：`list[int] = [1, "a"]` → 元素 1（String）对 `int` 不匹配 → 编译错误 `expected 'list[int]' but inferred 'list[int, str]'`。
3. `list[*]` 注解的参数为 `*` → 任意元素类型匹配（含混合）——通配注解的宽松语义保持不变。

## 行为变化（守卫与探针验证）

- `l : list[int] = [1, "a"]` → 编译错误（原 exit 0 静默通过）
- `l : list[*] = [1, "a"]` → 保持合法
- `l : list[int] = []` → 保持合法（空字面量规则）

## 验证记录（macOS arm64 / Apple M4，2026-09-11）

1. 守卫 `tests/type_annot/test_mixed_list_wildcard.al` 转正（exit 1 + `type mismatch for variable`）。
2. 正向：`list[*]` 混合、`list[int]` 同型、空列表全部通过（tests/type_annot/test_parametric_matrix.al）。
3. 全量套件无新回归。
