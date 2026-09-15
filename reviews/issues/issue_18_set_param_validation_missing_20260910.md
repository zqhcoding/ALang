# Issue #18: `set[T]` 参数化注解不校验元素类型（推断器对集合字面量不收集元素）

- **分类**：编译期类型校验完整性（§18.4）
- **风险等级**：中（参数化注解对 set 完全失效）
- **日期**：2026-09-10
- **状态**：resolved（2026-09-11 蓝军验收通过，见 tofix_issue_18_resolved.md）
- **发现阶段**：阶段 4（类型系统与语义专项）

## 现象

```
s : set[int] = {"a"}    # 编译通过，exit 0——str 元素进入 set[int] 注解变量
```

对照 list 同形态报错：`l : list[int] = ["a"]` → `type mismatch for variable 'l': expected 'list[int]' but inferred 'list[str]'`。

## 复现测试用例

- `tests/type_annot/test_set_elem_validation.al`（+`.expected`）— **当前预期失败（RED 守卫）**：期望 `EXIT_CODE=1` + `type mismatch for variable`；当前 exit 0。

## SPEC 引用

- §18.4 参数化类型注解：`list[T]`、`list[*]`、`dict[K,V]` 等「等参数化类型注解形式」；集合 `set[T]` 同属该家族（§11 集合 + 注解参数化语法通用）。
- 阶段 4 定案：参数化校验深度 = list/set 校验元素、dict 校验键值（#23）——set 缺口与本定案直接冲突。

## 源码证据

1. `lang/c/compiler/compiler.cc:530-532` — `InferTypeFromExpr` 的 `case ExprType_Set:` 仅 `result.kind = InferredType::Set; break;`——不像 List 分支（505-527）遍历元素收集 `params`。
2. `lang/c/compiler/compiler.cc:429-444` — `matches()` 的容器参数校验块：`if (params.empty()) { return true; }`——set 推断的 params 恒空 → 恒真。
3. 注解侧无问题：`CompileTypeDecl`（compiler.cc:346-357）已正确捕获 `set[int]` 的 `paramTypes = ["int"]`；错误消息构造器（compiler.cc:605-607）对 Set 也只输出 `"set"` 不带参数——修复时一并补 `set[int]` 形态。

## 危害

- `set[T]` 注解给用户「元素已校验」的错觉，实际零约束——与 list 行为不一致，破坏参数化注解家族的可预期性。

## 修复方案建议（供开发者合入）

1. `InferTypeFromExpr` 的 Set 分支镜像 List：遍历 `expr->expr.Set.values[]` 收集元素类型；全同型→该型，混型→单一 Wildcard 参数（与 List 的 allSame 逻辑一致，514-526 可直接复用/抽公共函数）。
2. 错误消息构造器 Set 分支补参数输出（`set[int]` 形态），与 List 对齐。
3. 验收标准：守卫转正；`tests/basic/test_type_param_annot.al`（含 set 正向用例）与全套件无回归；空集合 `s : set[int] = {}` 仍合法（params 空即放行的现有规则保留）。

## 关联

- 阶段 4 定案「参数化校验深度」；相邻 #23（dict 键值校验）、#22（混合通配匹配一切）
