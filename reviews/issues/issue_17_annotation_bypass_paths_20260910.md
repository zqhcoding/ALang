# Issue #17: 变量类型注解在三个赋值口子上失效（重赋值 / 已有变量后缀注解 / fstr 初始化）

- **分类**：编译期类型校验完整性（§3.3 / §18.5）
- **风险等级**：中（注解承诺的类型约束被静默绕过）
- **日期**：2026-09-10
- **状态**：resolved（2026-09-11 蓝军验收通过，见 tofix_issue_17_resolved.md）
- **发现阶段**：阶段 4（类型系统与语义专项）

## 现象

类型注解只在「带注解的初始化赋值」路径上生效；以下三个口子全部静默绕过（exit 0）：

| 口子 | 复现 | 结果 |
|---|---|---|
| ① 普通重赋值 | `x : int = 1` 然后 `x = "hi"` | x 变 str，无任何告警 |
| ② 已有变量的后缀注解 | `a = 5` 然后 `a = "s" : int` | a 变 str，无任何告警 |
| ③ fstr 初始化 | `n = 5` 然后 `x : int = %"v{n}"` | x == "v5"（str），type(x).name == "str" |

对照：`x : int = "hi"`（初始化即不匹配）正确报编译错误 `type mismatch for variable 'x': expected 'int' but inferred 'str'`——三条守卫期望统一到该消息。

## 复现测试用例（全部 RED 守卫，期望 `EXIT_CODE=1` + `type mismatch for variable`）

- `tests/type_annot/test_annot_reassign_bypass.al`（口子①）
- `tests/type_annot/test_annot_postfix_bypass.al`（口子②）
- `tests/type_annot/test_annot_fstr_bypass.al`（口子③）

## SPEC 引用

- §3.3 类型注解（注解语义 = 变量类型约束）
- §18.5 编译时类型推断与验证（验证规则目前只覆盖初始化字面量；SPEC 未明说重赋值是否校验——按 §3.3 注解语义与 §18.5 示例意图，**变量一经注解，后续赋值应受同一约束**；本单即按此真值提出）

## 源码证据

1. `lang/c/compiler/compiler.cc:901` — `ValidateTypeAnnotation` 仅在 `CompileAssign` 的**带注解赋值**分支被调用（`if (vt != End)`）；普通 `x = value` 路径从不查询已存的 `cd.varAnnotations[symIdx]`。
2. 口子②同路径：后缀注解挂在已有符号上时走了同一分支，但校验用 `stmt->stmt.Assign.value` 与新注解……实测未触发（推测：已有符号路径未进入该分支或 vt 提取为 End）——修复时以守卫为准。
3. 口子③：`ValidateTypeAnnotation`（compiler.cc:542-547）对推断结果 `Unknown` 直接 return（546-548）；fstr 在该位置推断为 Unknown（`InferTypeFromExpr` 的 `LiteralId_fstr` 映射存在于 compiler.cc:467-469，但赋值位置的 fstr 走 Call/fstr intrinsic 路径未达 Literal 分支）。

## 危害

- 注解形同虚设：任何后续赋值都能静默改型，§18.5 的「编译时验证」承诺只剩初始化瞬间；
- fstr 口子尤其隐蔽（字面量形态的 str 却完全跳过校验）。

## 修复方案建议（供开发者合入）

1. `CompileAssign` 普通 name-target 路径：赋值前查 `cd.varAnnotations[symIdx]`，非空则调用现有 `ValidateTypeAnnotation`（值可推断且不匹配 → 编译错误，消息与初始化路径一致）。
2. 口子②：后缀注解作用于已有变量时同样走该校验；并明确语义（覆盖旧注解 or 报 already-annotated——建议**报错**，改注解应重新声明，避免歧义）。
3. 口子③：fstr 在推断器中按 String 处理（让 `LiteralId_fstr` 映射在赋值位置可达；或在 ValidateTypeAnnotation 对 fstr 表达式特判 String）。
4. 验收标准：三条守卫转正；`tests/basic/test_type_*.al`、`tests/SPEC/18_other/5_type_inference` 无回归（未知类型表达式——函数调用结果等——仍跳过校验，不误伤）。

## 关联

- 阶段 4 测试目标「推断规则、验证错误信息精确」
- 相邻：#22（混合列表通配匹配一切——同属校验深度问题）、#21（拼写别名）
