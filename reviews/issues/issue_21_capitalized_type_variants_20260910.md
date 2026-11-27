# Issue #21: 类型名的大小写变体在两条路径上行为相反，应统一拒绝并给出指引（`string` 别名合法并写入 SPEC）

- 分类：类型名拼写规范（§3.3 / §3.3.5 / §28 命名约定一致性）
- 风险等级：低
- 日期：2026-09-10
- 状态：resolved（2026-09-11 审计方验收通过，见 tofix_issue_21_resolved.md）
- 发现阶段：阶段 4（类型系统与语义专项）

## 现象

同一个大写类型名，变量注解路径和返回注解路径的行为相互矛盾：

| 用例 | 变量注解路径 | 返回注解路径 |
|---|---|---|
| `Int` | `x : Int = "s"` → exit 0，静默放行（值按 str 直接入库，该路径根本不认识 "Int"） | `function f() : Int { return "s" }` → exit 1，TypeError（被当作 int 强制校验） |
| `Float` | 静默放行 | 强制校验（`"Float"` → SlotFloat） |
| `String` | `x : String = "s"` exit 0（放行） | 被当作 str 校验 |
| `string` | exit 0（放行） | 被当作 str 校验 |

## 定案（阶段 4，项目所有者确认）

- 合法拼写：`int` `float` `bool` `str` `bytes` `list` `set` `dict` `tensor` `void`，另外 `string` 作为 `str` 的合法别名，SPEC 写明。
- 其余拼写（`Int`/`Float`/`Bool`/`String`/`Void`/`Tensor` 等大小写变体）一律编译报错，沿用项目既有的指引错误写法：`'Int' is incorrect, use 'int'`
- 理由：与 snake_case 方法名的拒绝先例保持一致（`'to_string' is incorrect, use 'toString'`，SPEC §18.6）。一半报错一半静默最容易误导用户。

## 复现测试用例（RED 守卫，期望 `EXIT_CODE=1` + `is incorrect, use`）

- `tests/type_annot/test_capitalized_var_annot.al`（变量路径）
- `tests/type_annot/test_capitalized_ret_annot.al`（返回路径）

## SPEC 引用

- §3.3 类型注解、§3.3.5 返回类型注解（本次刷新写入合法清单与 `string` 别名；大写变体非法）
- §28 命名约定（指引错误惯例同源）

## 源码证据

1. `lang/c/vm/vm.h:2011-2034`（GetSlotTypeFromName）：`"int" || "Int"`、`"float" || "Float"`、`"string" || "String" || "str"`、`"Bool"`、`"Void"`、`"Tensor"` 这些大小写别名全部被返回路径接受并校验。这是大写变体在返回路径被强制校验的直接原因。
2. `lang/c/compiler/compiler.cc:399-419`（matches 映射表）与 `compiler.cc:314-332`（CompileTypeDecl 映射）都没有大写分支，所以变量路径对大写名静默放行，实质是 no-op。

## 危害

- 两条路径语义分裂：同一个错误拼写，一处报错、一处静默，用户无法形成正确的心智模型；
- 大写别名没有出现在任何文档里，属于意外形成的兼容行为。

## 修复方案建议（供开发者合入）

1. 注解类型名解析集中化之后（#19 的清单机制），清单外的名字统一报 `'X' is incorrect, use '<canonical>'`：`Int→int`、`Float→float`、`Bool→bool`、`String→str`、`Void→void`、`Tensor→tensor`；`string→str` 先归一化再放行（别名）。
2. `GetSlotTypeFromName` 移除大小写别名，或者由编译期拦截后运行期不再可达。两者选一，建议前者，保持单一事实源。
3. SPEC §3.3/§3.3.5/§18.5 写明合法清单、`string` 别名和变体拒绝规则（本阶段 T10 一并完成）。
4. 验收标准：两条守卫转为通过；`x : string = "s"` 与 `function f() : string` 保持合法；全套件无回归。

## 关联

- 阶段 4 定案 D；#19（合法清单机制，本单的别名和变体规则在 #19 之上完成）
