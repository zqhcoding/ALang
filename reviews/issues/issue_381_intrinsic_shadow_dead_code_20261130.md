# Issue #381: [compiler·高] 用户函数/类名与内置函数同名 → 静默死代码

- **分类**: 编译器（名字解析）
- **风险**: 高（`function len(x) { return 42 }` 定义后 `len([1,2,3])` 仍返回 3：用户函数连作为值都取不到）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-02，提交 `3b9ef22e`）

## 现象

内置调用快速路径查 `moduleScopeShadowedIntrinsics_/functionShadowedIntrinsics_/shadowedByLocal`，这三个集合只由**赋值语句**与**导入**登记；`function`/`class` 定义不登记，裸名字读取同路径。结果：同名函数/类定义后，调用与取值仍命中内置描述符。嵌套函数内定义 `function sum()` 同型（局部定义不登记 local 影子）。class 名撞 PascalCase 内置（WeakSet 等）同型。

## 影响

静默死代码；SPEC 未禁止重定义内置名（赋值形态已支持影子）。

## 修复方向

函数/类定义处登记三个影子集合（模块级/函数级/局部级对齐）；或编译期拒绝与内置同名的顶层定义（指引"换名或赋值绑定"）——按 SPEC 语义定论。守卫：模块级/嵌套函数级/类名三形态，断言调用与取值命中用户定义。

## 修复记录（2026-12-02）

1. **定义登记**（stmt_assign.cc CompileFunctionDef / stmt_class.cc CompileClass）：命名定义处登记影子——嵌套（函数/类体）定义入 `functionShadowedIntrinsics_`；模块级定义查 `FindGlobalSymbolIndex(name) < intrinsicSize_` 入 `moduleScopeShadowedIntrinsics_`。定义的符号登记本就把名字指到 intrinsic 的槽位（FindGlobalSymbolIndex 命中 intrinsic 索引），DefineFunc/DefineClass 运行期覆写该槽，读/调用路径经影子集改走 LoadGlobal/DoCall。
2. **子代码 clear 缺陷**：`functionShadowedIntrinsics_.clear()` 在进入子函数代码时清空**单一非栈集合**——父层刚登记的嵌套同名函数/赋值影子被抹掉（嵌套 `function min` 调用仍命中内置）。移除 clear：集合跨代码累积，`shadowedByLocal` 的局部索引 + IsOuterScopeSymbol 过滤保证跨层正确性（子层无同名局部时回落普通调用路径）。

探针：`function len` → 42、`function sum` → 99、`class WeakSet.tag` → "user"、嵌套 `function min` → 77；A/B 旧码全命中内置（3/2/RuntimeError/1）。守卫 `tests/builtin/test_intrinsic_shadow_definition.al` 四形态 + 赋值影子回归（描述符 type == "intrinsic"）。焦点回归 builtin/functions/class/error/module/basic/control_flow/coroutine 全绿。
