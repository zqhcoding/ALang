# tofix Issue #21: 类型名的大小写变体在两条路径上行为相反，统一为拒绝并给出指引

- **开发方修复**：2026-09-11
- **对应 issue**：`issue_21_capitalized_type_variants_20260910.md`（低，类型名拼写规范）
- **状态**：tofix（待审计方验收）

## 根因

同一个大写的类型名，在两条路径上的行为互相矛盾。变量注解这条路没有大写分支的处理：`x : Int = "s"` 静默通过，
实际上什么都没做。返回注解那条路里 `GetSlotTypeFromName` 接受 `Int`/`Float`/`Bool`/`String`/`Tensor`/
`Void` 这些大写别名，并且强制校验，所以 `function f() : Int { return "s" }` 会在运行期报 TypeError。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/compiler/compiler.cc` | 从 `LegalAnnotationName` 里拆出 `IsCanonicalAnnotationName`，负责小写规范拼写加 `string` 别名，作为唯一的判定来源。没命中时把名字按 ASCII 转小写再查一次：命中就用 `guide` 出参返回规范拼写。5 个注解调用点（变量 3 个 + 返回 2 个）统一走 `AnnotationNameError` 产出带指引的错误：`'Int' is incorrect, use 'int'`。这个做法和 §18.6 里拒绝 snake_case 方法名的惯例一致。 |
| `lang/c/vm/vm.h` | `GetSlotTypeFromName` 去掉全部大写别名（`Int`/`Float`/`Bool`/`String`/`Tensor`/`Void`），只保留小写规范名和 `string` 别名。编译期就会拦住，运行期不再可能走到这段代码，判定来源重新变成一个。 |

定案的规则：合法拼写就是小写规范拼写加 `string`（它是 str 的合法别名）；其余大小写变体一律编译报错。

## 验证记录（macOS arm64 / Apple M4，2026-09-11）

1. 两条守卫用例转为通过：`tests/type_annot/test_capitalized_var_annot.al`（`x : Int = "s"` → exit 1 加
   `'Int' is incorrect, use 'int'`）、`test_capitalized_ret_annot.al`（`function f() : Int` → exit 1，
   同样的指引消息，不再有运行期 TypeError）。
2. 别名没有回归：`x : string`/`function G() : string` 仍然合法（探针 exit 0）。
3. 全量套件：757 项，751 通过，6 个失败，失败的只是 issue #24 那 6 个 io stdin 用例（遗留问题，
   所有者指示保持 open）。type_annot 的 11 个预期失败守卫至此全部转为通过。SPEC 349/349。
