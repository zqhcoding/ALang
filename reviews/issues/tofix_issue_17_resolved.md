# tofix Issue #17: 变量类型注解在三个赋值口子上失效（重赋值 / 已有变量后缀注解 / fstr 初始化）

- **开发方修复**：2026-09-11
- **对应 issue**：`issue_17_annotation_bypass_paths_20260910.md`（中，编译期类型校验完整性）
- **状态**：tofix（待审计方验收）

## 根因

注解校验只在「带注解的初始化赋值」路径生效（`CompileAssign` 中 `localIndex == -1` 新符号分支内的
`if (stmt->stmt.Assign.typeName != nullptr)` 块），三个口子全部绕过：

1. **普通重赋值**：`x : int = 1` 后 `x = "hi"` 走「符号已存在」的第一 StoreLocal 分支，从不查询
   `cd.varAnnotations[symIdx]`，且该分支提前 `return true`。
2. **已有变量的后缀注解**：`a = 5` 后 `a = "s" : int`。解析器（ParseAssign 的 postTypeAnnot）
   正确把注解挂到 `stmt.Assign.typeName`，但编译器同样走第一分支提前返回，注解被整体丢弃。
3. **fstr 初始化**：`x : int = %"v{n}"`。词法器将 f-string 展开为 `"v" + fstr(n)` token 序列，
   AST 是 Binary(+) 链，`InferTypeFromExpr` 对 Binary/Call 均 default → Unknown，
   `ValidateTypeAnnotation` 对 Unknown 直接放行。

## 修复内容（lang/c/compiler/compiler.cc）

| 变更 | 说明 |
|---|---|
| 新增 `ResolveTypeAnnotation` 助手 | 类型注解表达式 → (varType, TypeAnnotation) 的解析集中化（CompileTypeDecl 与 CompileAssign 两份重复映射合一，为 #19/#21 的合法性清单收尾铺路） |
| 口子① | 第一 StoreLocal 分支：符号已存在且 `varAnnotations` 有记录 → 调用 `ValidateTypeAnnotation`（消息与初始化路径一致：`type mismatch for variable 'x': expected 'int' but inferred 'str'.`） |
| 口子② | 同分支追加：`typeName != nullptr` 时解析新注解 → 校验值 → 通过则更新 varTypes/varAnnotations（后缀注解 = 对已有变量重注解，语义按所有者裁决：验证该值） |
| 口子③ | `InferTypeFromExpr` 新增 Binary(+) 分支（任一侧 String → String；纯数值/list 拼接仍 Unknown）与 Call 分支（callee 名 `fstr` → String，fstr 内建恒返回 str） |

## 生态调整（本提交一并完成）

三个 JIT guard 测试（`tests/jit/test_guard_int_to_str.al`、`test_guard_cmp_evict.al`、
`test_guard_type_fail.al`）的循环局部变量 `v` 原声明为 `v = 0 : int`，靠**注解静默失效**才能在
运行期翻转型（`v = "hello"`/`v = 0.5`）。新语义下该代码是编译错误（正确行为），故去掉 `: int`
后缀。测试目标（未注解局部变量的运行期类型翻转触发 GUARD_TYPE side-exit）不变，三测试均
assert 型，exit 0 复验通过。

## 验证记录（macOS arm64 / Apple M4，2026-09-11）

1. **三条守卫转为常驻通过**：`test_annot_reassign_bypass.al` / `test_annot_postfix_bypass.al` /
   `test_annot_fstr_bypass.al` 全部 exit 1，消息均为 `type mismatch for variable 'X': expected 'int' but inferred 'str'.`，
   匹配各 .expected 模式。
2. **jit 三测试修正后复验**：`test_guard_int_to_str.al` / `test_guard_cmp_evict.al` /
   `test_guard_type_fail.al` 全部 exit 0（assert 全过）。
3. **正向不回归**：`tests/type_annot/` 12 个正向用例全过；重赋值合法路径（`x : int = 1; x = 2`、
   `void` 注解任意赋值）保持通过。
4. **全量套件**：757 项 / 747 过 / 10 失败 = 4 个其余 type_annot RED（#19×2 + #21×2，待后续提交）
   + 6 个 io stdin（issue #24，遗留）。失败清单与跟踪记录精确一致。SPEC 349/349。
