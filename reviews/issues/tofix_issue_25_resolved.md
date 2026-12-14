# tofix Issue #25: 参数化注解校验收尾：参数名合法性与位置形态溢出

- **开发方修复**：2026-09-11
- **来源**：审计方验收反馈（#19 验收后遗留的两处宽松边角。参数名合法性属 #19 清单机制在参数位上的延伸）
- **状态**：tofix（待审计方验收）

## 现象（两项均实测 exit 0）

1. **参数名不做合法性检查**：`x : list[foo] = []` 静默放行。`ResolveTypeAnnotation` 的参数循环
   直接 `push_back(参数名)`，零检查；空字面量靠 `matches()` 的 `params.empty() → true`
   提前返回保底；
   嵌套形态 `list[list[foo]]` 同样漏检；大小写变体参数 `list[Int]` 也放行。
2. **多参位置形态溢出不校验**：`matches()` 容器块对多参注解按 `min(元素数, 参数数)` 截断。
   `x : list[int, str] = [1, "a", 2.5]` 的第 3 元素（float）完全不受校验。

## 修复内容（lang/c/compiler/compiler.cc）

| 变更 | 说明 |
|---|---|
| `ResolveTypeAnnotation` 参数循环 | Name 参数与嵌套 TypeAnnotated 的 base 均过 `LegalAnnotationName`（`*` 通配合法）；未命中 → `baseLegal=false`，出参 `badName` 携带违规的名字（base 或参数），5 个调用点统一 `AnnotationNameError(badName, guide)` → `list[foo]` 报 not-supported、`list[Int]` 报 `'Int' is incorrect, use 'int'` |
| `matches()` 位置形态溢出 | `kind != Dict && paramTypes.size() > 1 && params.size() > paramTypes.size()` → `return false`（位置形态必须覆盖每个元素；Dict 的 `[K,V]` 为键值列式、params 始终为 2 列，不受影响） |

**语义定论**：位置形态（`list[int, str]`）元素数超出参数数即编译错误；元素数少于参数数与空字面量
维持放行（注解过度指定无害）。参数名超出清单即编译错误（与 base 名同消息、同指引惯例）。

## 验证记录（macOS arm64 / Apple M4，2026-09-11）

1. **两条守卫转正**：`tests/type_annot/test_param_name_legality.al`（`list[foo] = []` → exit 1 +
   not a supported annotation type，消息指向 'foo'）、`test_positional_overflow.al`（3 元素过 2 参 →
   exit 1 + `expected 'list[int, str]' but inferred 'list[int, str, float]'`）。
2. **正向伴随**：`test_parametric_pos_ok.al`，覆盖 `list[*]`、`list[list[str]]`、`list[int, str]` 精确
   元素数、`dict[str, int]` 三键值（列式不受溢出规则影响）、`set[str]`，全部通过。
3. **指引不回归**：`list[Int]` → `'Int' is incorrect, use 'int'`（guide 机制覆盖参数位）。

## 嵌套缺口补修（2026-09-11，审计方验收实测 list[list[foo]]/list[list[Int]] 仍放行）

**根因**：上一轮修复只在参数循环里检查了嵌套 TypeAnnotated 的 base 这一层，没有递归进入
嵌套注解自身的参数；且 `TypeAnnotation` 是扁平的 string 向量，嵌套参数（`list[list[str]]` 的内层
`str`）在解析时即被丢弃，`matches()` 对嵌套元素完全没有约束（`[["a", 5]]` 能通过 `list[list[str]]`）。
另外还发现 multi-assign 注解路径（compiler.cc `a : int, b : str = ...`）残留一份旧的内联解析
副本：没有任何合法性检查，还缺少 `bytes` 映射（#20 未覆盖）。

| 变更（lang/c/compiler/） | 说明 |
|---|---|
| `ValidateTypeExprNames`（新，compiler.cc） | 递归校验注解树中任意深度的所有名字（base + 参数，Name/Wildcard/嵌套 TypeAnnotated）；违规名填入 `badName`/`guide` |
| `ResolveTypeAnnotation` | 前置 `ValidateTypeExprNames` 全树校验（替代散落的单层检查）；嵌套 TypeAnnotated 参数递归解析为结构化注解 |
| `TypeAnnotation.paramAnnotations`（新，compiler.h） | 与 `paramTypes` 平行的嵌套注解向量；扁平参数为空项，`matches()` 回退到扁平 string（既有行为零变化） |
| `matches()` | 参数位优先取 `paramAnnotations[ai]`（非空时），嵌套匹配经既有递归 `params[i].matches(paramAnn)` 自然生效 |
| multi-assign 内联副本 | 整体替换为 `ResolveTypeAnnotation` 加统一报错。合法性、`bytes`、嵌套三个缺口一并消除 |
| 消息渲染递归化 | `ParamKindsString` 容器 kind 递归（嵌套推断渲染 `list[list[str, int]]` 而非 `list[unknown]`）；`AnnotationTypeString`（新）渲染嵌套注解的期望侧 |

**验证**（macOS arm64 / Apple M4）：`list[list[foo]]`/`list[list[list[Int]]]]`/`list[dict[foo, int]]`
→ exit 1 not-supported；`list[list[Int]]` → `'Int' is incorrect, use 'int'`（任意深度 guide 生效）；
`list[list[str]] = [["a", 5]]` → `expected 'list[list[str]]' but inferred 'list[list[str, int]]'`；
正向 `test_nested_param_ok.al`（深嵌套/嵌套通配/`list[dict[str,int]]`/`list[set[int]]`/multi-assign
带注解目标）全过。新守卫：`test_nested_param_legality.al`、`test_nested_param_case_guide.al`、
`test_nested_param_mismatch.al`（+ .expected）。全量 774/774、SPEC 全过。
