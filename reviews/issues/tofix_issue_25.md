# tofix Issue #25: 参数化注解校验收口——参数名合法性与位置形态溢出

- **红方修复**：2026-09-11
- **来源**：蓝军验收反馈（#19 验收后遗留的两处宽松边角；参数名合法性属 #19 清单机制的参数位延伸）
- **状态**：tofix（待蓝军验收）

## 现象（两项均实测 exit 0）

1. **参数名不做合法性检查**：`x : list[foo] = []` 静默放行——`ResolveTypeAnnotation` 的参数循环
   直接 `push_back(参数名)` 零检查，空字面量经 `matches()` 的 `params.empty() → true` 早退兜底；
   嵌套形态 `list[list[foo]]` 同漏；大小写变体参数 `list[Int]` 亦放行。
2. **多参位置形态溢出不校验**：`matches()` 容器块对多参注解按 `min(元素数, 参数数)` 截断——
   `x : list[int, str] = [1, "a", 2.5]` 的第 3 元素（float）完全不受校验。

## 修复内容（lang/c/compiler/compiler.cc）

| 变更 | 说明 |
|---|---|
| `ResolveTypeAnnotation` 参数循环 | Name 参数与嵌套 TypeAnnotated 的 base 均过 `LegalAnnotationName`（`*` 通配合法）；未命中 → `baseLegal=false`，`badName` 出参携带 offending 名（base 或参数），5 个调用点统一 `AnnotationNameError(badName, guide)` → `list[foo]` 报 not-supported、`list[Int]` 报 `'Int' is incorrect, use 'int'` |
| `matches()` 位置形态溢出 | `kind != Dict && paramTypes.size() > 1 && params.size() > paramTypes.size()` → `return false`（位置形态必须覆盖每个元素；Dict 的 `[K,V]` 为键值列式、params 恒为 2 列，不受影响） |

**语义定案**：位置形态（`list[int, str]`）元素数超出参数数 = 编译错误；元素数少于参数数与空字面量
维持放行（注解过度指定无害）。参数名超出清单 = 编译错误（与 base 名同消息、同指引惯例）。

## 验证记录（macOS arm64 / Apple M4，2026-09-11）

1. **两条守卫转正**：`tests/type_annot/test_param_name_legality.al`（`list[foo] = []` → exit 1 +
   not a supported annotation type，消息指向 'foo'）、`test_positional_overflow.al`（3 元素过 2 参 →
   exit 1 + `expected 'list[int, str]' but inferred 'list[int, str, float]'`）。
2. **正向伴随**：`test_parametric_pos_ok.al`——`list[*]`、`list[list[str]]`、`list[int, str]` 精确
   元素数、`dict[str, int]` 三键值（列式不受溢出规则影响）、`set[str]` 全过。
3. **指引不回归**：`list[Int]` → `'Int' is incorrect, use 'int'`（guide 机制覆盖参数位）。
