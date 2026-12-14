# Issue #19: 注解类型名合法性未校验——未知名/类名静默无操作（no-op），应编译报错并列出合法类型清单

- **分类**：编译期类型校验完整性（§3.3 / §3.3.5 / §18.5）
- **风险等级**：中（注解静默失效 + 拼写错误无提示）
- **日期**：2026-09-10
- **状态**：resolved（2026-09-11 审计方验收通过，见 tofix_issue_19_resolved.md）
- **发现阶段**：阶段 4（类型系统与语义专项）

## 现象

类型注解位置出现的**任何未知标识符**都被静默接受（exit 0），注解完全失效：

```
x : foo = 1                              # exit 0，编造名
function f() : foo { return "s" }        # exit 0，编造名返回注解不检查
class Circle { r = 1 }
function F() : Circle { return Circle() }   # exit 0，类名返回注解
c : Circle = Circle()                       # exit 0，类名变量注解
```

对照：内置类型名都正常工作（`x : int = "s"` 报错、`: bytes` 返回路径校验、`t : tensor = 5` 编译错误）。

## 复现测试用例（RED 守卫，期望 `EXIT_CODE=1` + `not a supported annotation type`）

- `tests/type_annot/test_unknown_type_name.al`
- `tests/type_annot/test_class_type_annot.al`（类名 var + return 两形态）

## SPEC 引用与定论（阶段 4）

- §3.3.5 函数返回类型注解：示例仅 int/str/void，未定义合法集合与未知名行为——**结论：SPEC 写明合法类型清单与规则**：
  - 合法注解类型名（小写规范拼写，`string` 为 `str` 的合法别名，见 #21）：`int` `float` `bool` `str` `string` `bytes` `list` `set` `dict` `tensor` `void`
  - **类名不支持作为注解类型**（当前版本）——应报编译错误；未来支持类类型注解另立特性
  - 不在清单内的名字一律编译报错（指导性错误，附清单）

## 源码证据（三层保底叠加导致静默 no-op）

1. `lang/c/compiler/compiler.cc:311-332`（CompileTypeDecl）/ 同型逻辑在带注解赋值分支（~866-884）：未知名 → `varType = End` → `Inst_DeclareVar` 无运行时约束，且 `if (vt != End)` 使 ValidateTypeAnnotation 被跳过。
2. `lang/c/compiler/compiler.cc:417-419`（InferredType::matches）：`annotation.baseType` 不在已知集 → `return true`（放行一切）。
3. `lang/c/vm/vm.h:2011-2034`（GetSlotTypeFromName）：未知名 → `SlotInvalid` → `InstReturnVal` 的校验被 `expectedType != SlotInvalid` 条件跳过——**返回注解路径对未知名也不检查**。

## 危害

- 拼写错误（`x : Float`、`x : List`——见 #21；`x : stirng`）全部静默失效，用户以为有类型保护；
- 类名注解给用户「已支持」错觉，实际零检查。

## 修复方案建议（供开发者合入）

1. 注解类型名解析集中化：CompileTypeDecl / 带注解赋值分支对 `ann.baseType` 先查合法清单（含 `string` 别名归一为 str），不在清单 → `ReportError("'<name>' is not a supported annotation type (supported: int, float, bool, str, string, bytes, list, set, dict, tensor, void)")` 并 exit(1)。
2. 返回注解同清单校验（编译期即可查，无需等运行期 SlotInvalid）。
3. `InferredType::matches` 补 `bytes` 分支（当前 `x : bytes = 5` 静默通过——bytes 的完整缺口单独立单跟踪，见 #20，不阻塞本修复）。
4. 验收标准：两条守卫从 RED 转 GREEN；`tests/basic/test_type_*.al`、SPEC 18 系列、`tests/graph/`（tensor 注解）无回归。

## 关联

- 阶段 4 定论 E（SPEC 写明支持与规则 + 正常报错 + issue）
- #20（bytes 为后补类型，检查流程未补齐）、#21（大写变体拒绝）
