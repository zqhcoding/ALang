# tofix Issue #19: 注解类型名合法性未校验——未知名/类名静默 no-op

- **红方修复**：2026-09-11
- **对应 issue**：`issue_19_annotation_type_name_legality_20260910.md`（中，编译期类型校验完整性）
- **状态**：tofix（待蓝军验收）

## 根因

三层兜底叠加导致未知名/类名注解全部静默 no-op：`ResolveTypeAnnotation`（原 CompileTypeDecl /
CompileAssign 内联映射）未知名 → varType=End 无运行时约束；`InferredType::matches` 未知名 →
`return true` 放行一切；`GetSlotTypeFromName` 未知名 → SlotInvalid 跳过返回校验。类名
（`c : Circle`、`function F() : Circle`）同路静默通过，给用户「已支持」错觉。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/compiler/compiler.cc` | ①新增 `LegalAnnotationName`（合法清单：int float bool str string bytes list set dict tensor void，`string` 为 str 的合法别名）+ `AnnotationTypeError` 消息构造 ②`ResolveTypeAnnotation` 增加 `baseLegal` 出参（Name 与 TypeAnnotated 两条分支均查清单）③变量注解三处调用点（CompileTypeDecl、CompileAssign 新符号、CompileAssign 已有符号后缀重注解）对 `!baseLegal` 报编译错误：`'X' is not a supported annotation type (supported: ...)` ④`CompileFunctionDef` 返回注解两分支（Name / TypeAnnotated base）同清单编译期校验——运行期 SlotInvalid 路径不再可达 |

**语义**：类名当前版本不支持作为注解类型（未来另立特性）；清单外一律编译报错并附清单。
`bytes` 名已入清单（接线在 #20 完成，本提交后 `x : bytes = 5` 行为不变）。

## 验证记录（macOS arm64 / Apple M4，2026-09-11）

1. **两条守卫转正**：`tests/type_annot/test_unknown_type_name.al`（`x : foo = 1` → exit 1 +
   not a supported annotation type）、`test_class_type_annot.al`（`c : Circle` 与
   `function F() : Circle` 双形态 → exit 1，消息指向 'Circle'）。
2. **合法名不回归**：`x : string`/`function G() : string`（别名）、`t : tensor`、`y : void`、
   `list[str]` 参数化保持通过（type_annot 类别 23 用例全过，含 12 正向）。
3. **全量套件**：757 项 / 749 过 / 8 失败 = #21 的 2 个大写变体 RED（待下一提交）+ 6 个 io stdin
   （issue #24，遗留）。SPEC 349/349。

## 勘误（2026-09-11）

参数化注解的**参数名**不在本单清单机制覆盖内（`list[foo] = []` 当时仍静默放行）——由蓝军验收
反馈立项 **#25** 收口（参数名合法性 + 位置形态溢出），见 `tofix_issue_25.md`。
