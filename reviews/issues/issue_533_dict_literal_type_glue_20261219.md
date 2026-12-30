# Issue #533: [lexer·中] 字典字面量 `{1:int}` 被字面量类型胶水吞掉冒号静默变集合

- 类别：词法/字面量
- 风险：中（数据结构静默变形：dict 变 set，后续下标赋值报错或行为错位）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-19 开发方修复完成，待审计方验收；修复记录见 reviews/issues/tofix_issue_533.md）

## 现象（实测，macOS arm64 release）

```al
d = {1:int}
type(d).name      # "set"，值 {1}
d3 = {1: int}     # 间隔形态正常 dict（对照）
d2 = {1: intValue}  # 标识符形态正常 dict（对照）
```

键后紧跟裸标量类型名的字典字面量，冒号被字面量类型胶水吞掉。#378 修复覆盖了 `5:str` 与 `{1:intValue}` 标识符续接形态，容器内"键后紧跟裸类型名"形态遗留。

## 复现测试用例

`tests/lexer/test_dict_literal_type_glue.al`（守卫已写入仓库，当前 RED：`{1:int} was glued into a set, got set`）。

## SPEC 引用

§10.1（字典字面量语法）；§2.4/字面量类型后缀（胶水须有词边界）。

## 源码证据

`lang/c/lexer/literal.cc` 字面量类型匹配的冒号后缀判定在容器字面量上下文未排除键值冒号。

## 修复方向

容器字面量解析上下文禁用类型后缀胶水（或要求词边界后非 `:`——`{1:int}` 的冒号是键值分隔符不是类型后缀）。
