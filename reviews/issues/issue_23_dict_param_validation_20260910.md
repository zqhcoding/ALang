# Issue #23: `dict[K, V]` 参数不参与校验——按定案补齐键值推断与匹配（spec-first）

- **分类**：编译期类型校验深度（§18.4）
- **风险等级**：中
- **日期**：2026-09-10
- **状态**：resolved（2026-09-11 审计方验收通过，见 tofix_issue_23_resolved.md）
- **发现阶段**：阶段 4（类型系统与语义专项）

## 定案与现状

**定案（阶段 4，项目所有者确认）**：dict[K, V] 参数参与校验，与 list/set 的元素校验对齐。可行性评估结论：实现不复杂（~45 行、全部在 compiler.cc、无 VM 改动），可行。

现状：注解参数已被捕获（`d : dict[str, int]` 的 `paramTypes = ["str", "int"]`，由 CompileTypeDecl 通用提取），但键值推断缺失，校验从未发生：

```
d : dict[str, int] = {1: "a"}     # exit 0——int 键 + str 值静默通过
d : dict[str, int] = {"k": "v"}   # exit 0——值类型错也通过
d : dict[str] = [1, 2]            # exit 1（基础类型 list≠dict 校验正常）
```

## 复现测试用例

- `tests/type_annot/test_dict_param_validation.al`（+`.expected`）当前预期失败（RED 守卫）：期望 `EXIT_CODE=1` 加 `type mismatch for variable`；当前 exit 0。
- 正向用例（T9 矩阵覆盖）：`d : dict[str, int] = {"k": 1}` 保持合法；基础类型不匹配仍报错。

## SPEC 引用

- §18.4：「支持 `list[T]`、`list[*]`、`dict[K,V]` 等参数化类型注解形式」。该节提及 dict 形式但未定义校验深度；本阶段 SPEC 刷新直接写明 dict[K, V] 校验键与值（目标态）。实现缺口由本单跟踪（spec-first，沿用 Unicode 先例）。

## 源码证据

1. `lang/c/compiler/compiler.cc:530-532`（InferTypeFromExpr）：`case ExprType_Dict:` 仅 `result.kind = Dict`，不像 List 分支那样收集元素；AST 已备 `Dict.keys[]/values[]` 双数组（ast_node.h:211-214）。
2. `lang/c/compiler/compiler.cc:429-444`（matches）：容器参数块仅处理 List/Set，Dict 落空。
3. 注解侧无需改动：CompileTypeDecl:346-357 已把 `["str","int"]` 存入 `ann.paramTypes`。

## 危害

- `dict[K,V]` 写了之后不做校验，相当于一个看起来像类型守卫的注释，用户得到零保护。

## 修复方案建议（供开发者合入，四点小改）

| 改动点 | 位置 | 内容 |
|---|---|---|
| ① 键值推断 | `InferTypeFromExpr` ExprType_Dict 分支（530-532） | 遍历 `keys[]`：全部同型则取该型，混型则取 Wildcard；`values[]` 同理；`result.params = [keyType, valueType]`（参照 List 分支 505-527，可抽取公共 helper） |
| ② 匹配 | `matches()` 容器块（429-444 旁） | 加 Dict 分支：`params[0]↔paramTypes[0]`、`params[1]↔paramTypes[1]`；注解参数缺失或为 `*` 时按现有通配语义；与 #22 的「通配推断仅配 `*` 注解」规则一致 |
| ③ 消息 | 错误消息构造器（600-617） | Dict 分支输出 `dict[str, int]` 形态；当前只有 List 带参数，Set 输出裸类型名 |
| ④ 空字面量 | 同① | `{}` 推断出的 params 为空，沿用「空推断放行」的现有规则（`d : dict[str, int] = {}` 合法） |

验收标准：守卫用例转为通过；`{"k": 1}` 对 `dict[str, int]` 通过、`{1: "a"}` 报错、`{}` 放行、基础类型不匹配报错；全套件无回归。

## 关联

- 阶段 4 定案 C。同族 #18（set）、#22（通配规则）
