# tofix Issue #77: `catch e : function` 解析拒绝

- **修复**: 2026-09-24
- **对应 issue**: `issue_77_catch_function_filter_reject_20260923.md`
- **状态**: tofix（待蓝军验收）

## 根因与修复

`ParseTry` 的 catch 类型解析走 `ParseTypeExpr` → `ParseIdentifier`，只接受
Identifier 与 `this`/`void`/`ops` 关键字；`function` 是关键字
（KwId_function，keyword.list 第 26 行）不在集合内，SPEC §18.1.5 清单
明文包含 `function`。

修复：采用 issue 修复建议的方案 (a)——`ParseTry` 的 `:` 类型解析处对
`function` 关键字特判（`MakeNameExpr(GetToken())` 生成 NameExpr）；编译器
本就直接把 `catchTypeNames[ci]->expr.Name.identifier` 写入常量池供
`Inst_TypeCheck` 使用，VM 侧 `SlotFunction → "function"` 映射既有，补齐
解析即通。作用域严格限定在 catch 过滤器（变量注解的合法性清单由 §18.5
管辖，不受影响）。

## 验证记录（红方）

- 守卫 `tests/exception/test_catch_function_filter.al` 转正（抛出函数值
  被 `catch e : function` 匹配并可调用）。
- 既有 catch 面回归：typed catch 四形态、multi-catch、SPEC type_filter
  套件全绿。
