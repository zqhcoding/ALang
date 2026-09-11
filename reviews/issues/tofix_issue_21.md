# tofix Issue #21: 类型名大小写变体两路径行为相反——统一拒绝并指引

- **红方修复**：2026-09-11
- **对应 issue**：`issue_21_capitalized_type_variants_20260910.md`（低，类型名拼写规范）
- **状态**：tofix（待蓝军验收）

## 根因

同一个大写类型名在两条路径行为自相矛盾：变量注解路径无大写分支（`x : Int = "s"` 静默放行，
实质 no-op），返回注解路径 `GetSlotTypeFromName` 接受 `Int`/`Float`/`Bool`/`String`/`Tensor`/
`Void` 大写别名并强制校验（`function f() : Int { return "s" }` → 运行期 TypeError）。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/compiler/compiler.cc` | `LegalAnnotationName` 拆出 `IsCanonicalAnnotationName`（小写规范拼写 + `string` 别名，单一事实源）；未命中时对名字做 ASCII 小写归一再查——命中则经 `guide` 出参返回规范拼写，5 个注解调用点（变量 3 + 返回 2）统一经 `AnnotationNameError` 产出指引错误：`'Int' is incorrect, use 'int'`（与 §18.6 snake_case 方法名拒绝惯例同源） |
| `lang/c/vm/vm.h` | `GetSlotTypeFromName` 移除全部大写别名（`Int`/`Float`/`Bool`/`String`/`Tensor`/`Void`），保留小写规范名与 `string` 别名——编译期拦截后运行期不再可达，恢复单一事实源 |

**定案落地**：合法拼写 = 小写规范拼写 + `string`（str 的合法别名）；其余大小写变体一律编译报错。

## 验证记录（macOS arm64 / Apple M4，2026-09-11）

1. **两条守卫转正**：`tests/type_annot/test_capitalized_var_annot.al`（`x : Int = "s"` → exit 1 +
   `'Int' is incorrect, use 'int'`）、`test_capitalized_ret_annot.al`（`function f() : Int` → exit 1，
   同指引消息，不再运行期 TypeError）。
2. **别名不回归**：`x : string`/`function G() : string` 保持合法（探针 exit 0）。
3. **全量套件**：757 项 / 751 过 / 6 失败 = 仅 issue #24 的 6 个 io stdin（遗留，所有者指示 open）。
   全部 11 个 type_annot RED 守卫转正完毕。SPEC 349/349。
