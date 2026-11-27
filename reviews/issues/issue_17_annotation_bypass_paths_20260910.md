# Issue #17: 变量类型注解在三个赋值入口上失效（重赋值 / 已有变量后缀注解 / fstr 初始化）

- **分类**：编译期类型校验完整性（§3.3 / §18.5）
- **风险等级**：中（注解承诺的类型约束被静默绕过）
- **日期**：2026-09-10
- **状态**：resolved（2026-09-11 审计方验收通过，见 tofix_issue_17_resolved.md）
- **发现阶段**：阶段 4（类型系统与语义专项）

## 现象

类型注解只在「带注解的初始化赋值」这一条路径上生效；以下三个入口都会静默绕过注解校验（exit 0）：

| 入口 | 复现 | 结果 |
|---|---|---|
| ① 普通重赋值 | `x : int = 1` 然后 `x = "hi"` | x 变 str，无任何告警 |
| ② 已有变量的后缀注解 | `a = 5` 然后 `a = "s" : int` | a 变 str，无任何告警 |
| ③ fstr 初始化 | `n = 5` 然后 `x : int = %"v{n}"` | x == "v5"（str），type(x).name == "str" |

对照：`x : int = "hi"`（初始化即不匹配）正确报编译错误 `type mismatch for variable 'x': expected 'int' but inferred 'str'`。三条守卫测试期望统一到该消息。

## 复现测试用例（全部 RED 守卫，期望 `EXIT_CODE=1` + `type mismatch for variable`）

- `tests/type_annot/test_annot_reassign_bypass.al`（入口①）
- `tests/type_annot/test_annot_postfix_bypass.al`（入口②）
- `tests/type_annot/test_annot_fstr_bypass.al`（入口③）

## SPEC 引用

- §3.3 类型注解（注解语义 = 变量类型约束）
- §18.5 编译时类型推断与验证。验证规则目前只覆盖初始化字面量；SPEC 没有写明重赋值是否校验。按 §3.3 的注解语义与 §18.5 的示例意图，**变量一经注解，后续赋值应受同一约束**；本单即按此真值提出。

## 源码证据

1. `lang/c/compiler/compiler.cc:901` — `ValidateTypeAnnotation` 仅在 `CompileAssign` 的**带注解赋值**分支被调用（`if (vt != End)`）；普通 `x = value` 路径从不查询已存的 `cd.varAnnotations[symIdx]`。
2. 入口②走同一条路径：后缀注解挂在已有符号上时进入同一分支，但校验用 `stmt->stmt.Assign.value` 与新注解比较，实测未触发。推测原因是已有符号路径未进入该分支，或 vt 提取为 End。修复时以守卫测试为准。
3. 入口③：`ValidateTypeAnnotation`（compiler.cc:542-547）对推断结果 `Unknown` 直接 return（546-548）；fstr 在该位置推断为 Unknown。`InferTypeFromExpr` 的 `LiteralId_fstr` 映射存在于 compiler.cc:467-469，但赋值位置的 fstr 走 Call/fstr intrinsic 路径，没有到达 Literal 分支。

## 危害

- 注解形同虚设：任何后续赋值都能静默改型，§18.5 的「编译时验证」承诺只剩初始化瞬间这一处；
- fstr 初始化这个入口尤其隐蔽（字面量形态的 str 却完全跳过校验）。

## 修复方案建议（供开发者合入）

1. `CompileAssign` 普通 name-target 路径：赋值前先查 `cd.varAnnotations[symIdx]`，非空则调用现有 `ValidateTypeAnnotation`（值可推断且不匹配时报编译错误，消息与初始化路径一致）。
2. 入口②：后缀注解作用于已有变量时同样走该校验；并明确语义：是覆盖旧注解，还是报 already-annotated 错误。建议报错；修改注解应通过重新声明完成，避免歧义。
3. 入口③：fstr 在推断器中按 String 处理，让 `LiteralId_fstr` 映射在赋值位置可达；或者在 ValidateTypeAnnotation 中对 fstr 表达式特判为 String。
4. 验收标准：三条守卫用例转为通过；`tests/basic/test_type_*.al`、`tests/SPEC/18_other/5_type_inference` 无回归。函数调用结果这类未知类型表达式仍跳过校验，不误伤。

## 关联

- 阶段 4 测试目标「推断规则、验证错误信息精确」
- 相邻：#22（混合列表的通配会匹配一切，同属校验深度问题）、#21（拼写别名）
