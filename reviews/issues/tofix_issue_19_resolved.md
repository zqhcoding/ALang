# tofix Issue #19: 注解类型名合法性未校验，未知名与类名静默 no-op

- **开发方修复**：2026-09-11
- **对应 issue**：`issue_19_annotation_type_name_legality_20260910.md`（中，编译期类型校验完整性）
- **状态**：tofix（待审计方验收）

## 根因

三层默认放行逻辑叠加，导致未知名和类名注解全部静默 no-op：
`ResolveTypeAnnotation`（原 CompileTypeDecl / CompileAssign 内联映射）遇到未知名时
置 varType=End，不产生运行时约束；`InferredType::matches` 遇到未知名时
`return true`，放行一切；`GetSlotTypeFromName` 遇到未知名时返回 SlotInvalid，
跳过返回值校验。类名（`c : Circle`、`function F() : Circle`）沿同一路径静默通过，
给用户「已支持」的错觉。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/compiler/compiler.cc` | ①新增 `LegalAnnotationName`（合法清单：int float bool str string bytes list set dict tensor void，`string` 是 str 的合法别名）和 `AnnotationTypeError` 消息构造 ②`ResolveTypeAnnotation` 增加 `baseLegal` 出参（Name 与 TypeAnnotated 两条分支都查清单）③变量注解的三处调用点（CompileTypeDecl、CompileAssign 新符号、CompileAssign 已有符号后缀重注解）对 `!baseLegal` 报编译错误：`'X' is not a supported annotation type (supported: ...)` ④`CompileFunctionDef` 返回注解的两条分支（Name / TypeAnnotated base）用同一清单做编译期校验，运行期 SlotInvalid 路径不再可达 |

语义：类名在当前版本不支持作为注解类型（未来另立特性）；清单之外的名字一律
编译报错，错误消息附上清单。`bytes` 名已入清单（接线在 #20 完成，本提交后
`x : bytes = 5` 行为不变）。

## 验证记录（macOS arm64 / Apple M4，2026-09-11）

1. 两个守卫转为正式用例：`tests/type_annot/test_unknown_type_name.al`（`x : foo = 1` → exit 1，
   报 not a supported annotation type）、`test_class_type_annot.al`（`c : Circle` 与
   `function F() : Circle` 两种形态 → exit 1，消息指向 'Circle'）。
2. 合法名不回归：`x : string`、`function G() : string`（别名）、`t : tensor`、`y : void`、
   `list[str]` 参数化全部保持通过（type_annot 类别 23 个用例全过，其中 12 个正向）。
3. 全量套件：757 项，749 过，8 个失败。失败构成：#21 的 2 个大写变体 RED（待下一提交），
   加上 6 个 io stdin 项（issue #24，遗留）。SPEC 349/349。

## 勘误（2026-09-11）

参数化注解的参数名不在本单清单机制的覆盖范围内（`list[foo] = []` 当时仍静默
放行）。该缺口由审计方验收反馈立项 #25 专项处理（参数名合法性 + 位置形态溢出），
见 `tofix_issue_25.md`。
