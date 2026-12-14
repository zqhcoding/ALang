# Issue #18: `set[T]` 参数化注解不校验元素类型（推断器对集合字面量不收集元素）

- **分类**：编译期类型校验完整性（§18.4）
- **风险等级**：中（参数化注解对 set 完全失效）
- **日期**：2026-09-10
- **状态**：resolved（2026-09-11 审计方验收通过，见 tofix_issue_18_resolved.md）
- **发现阶段**：阶段 4（类型系统与语义专项）

## 现象

```
s : set[int] = {"a"}    # 编译通过，exit 0——str 元素进入 set[int] 注解变量
```

对照形状相同的 list 会报错：`l : list[int] = ["a"]` → `type mismatch for variable 'l': expected 'list[int]' but inferred 'list[str]'`。

## 复现测试用例

- `tests/type_annot/test_set_elem_validation.al`（+`.expected`）— 当前预期失败，作为回归守卫：期望 `EXIT_CODE=1`，错误信息含 `type mismatch for variable`；当前 exit 0。

## SPEC 引用

- §18.4 参数化类型注解：列出 `list[T]`、`list[*]`、`dict[K,V]` 等参数化注解形式；集合 `set[T]` 也属于同一类（§11 集合 + 注解参数化语法通用）。
- 阶段 4 结论：参数化校验深度为 list/set 校验元素、dict 校验键值（#23）。set 的这个缺口与该定论直接冲突。

## 源码证据

1. `lang/c/compiler/compiler.cc:530-532`：`InferTypeFromExpr` 的 `case ExprType_Set:` 只写了 `result.kind = InferredType::Set; break;`，不像 List 分支（505-527）那样遍历元素并收集 `params`。
2. `lang/c/compiler/compiler.cc:429-444`：`matches()` 里的容器参数校验块写着 `if (params.empty()) { return true; }`。set 推断出的 params 始终为空，因此校验始终通过。
3. 注解这一侧没有问题：`CompileTypeDecl`（compiler.cc:346-357）已正确捕获 `set[int]` 的 `paramTypes = ["int"]`。错误消息构造函数（compiler.cc:605-607）对 Set 也只输出 `"set"` 而不带参数，修复时一起改成 `set[int]` 形态。

## 危害

- `set[T]` 注解让用户以为元素已经被校验，实际上完全没有约束。这与 list 的行为不一致，也让参数化注解这一类写法的可预期性失效。

## 修复方案建议（供开发者合入）

1. `InferTypeFromExpr` 的 Set 分支照 List 分支实现：遍历 `expr->expr.Set.values[]` 收集元素类型；全部同一类型就用该类型，类型不一致就填一个 Wildcard 参数。这与 List 的 allSame 逻辑一致，514-526 可以直接复用或抽成公共函数。
2. 错误消息构造函数的 Set 分支补上参数输出（`set[int]` 形态），与 List 一致。
3. 验收标准：守卫用例转为通过；`tests/basic/test_type_param_annot.al`（含 set 正向用例）与全套件无回归；空集合 `s : set[int] = {}` 仍然合法（params 为空即放行的现有规则保留）。

## 关联

- 阶段 4 定论「参数化校验深度」；相邻的 #23（dict 键值校验）、#22（混合通配匹配一切）
