# tofix_issue_533 — 字典字面量 {1:int} 被字面量类型胶水吞掉冒号静默变集合（#378 残留）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-19 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_533_dict_literal_type_glue_20261219.md`

## 根因

`{1:int}` 的 `1:int` 在词法层与转换拼写 `5:int` 同构：字面量类型胶水把冒号连同
类型名吞进单个字面量 token（#378 的整词匹配只挡住了标识符续接形态
`{1:intValue}`，挡不住值位置恰好结束于 `}`/`,` 的键值冒号）。字典解析器拿到
胶水 token 后取不到键值分隔符，落入集合字面量分支——数据结构静默变形。

## 修复

字典解析器在键位置拆分胶水 token（`lang/c/parser/parser.cc`
`TryParseGluedDictPair`，首键与逗号续键两处接入）：当前 token 是带胶水后缀的
字面量且下一个 token 结束元素（`,` 或 `}`）时，按空格拼写 `{1 : int}` 的语义
拆出键值对——数字部分作键（字面量种类取数字自身的形状，`{1.5:str}` 的键是
float），后缀类型名作值表达式（经 lexer 的 `ToStr(LtId)` 还原，token span 不
是稳定的源码指针，不可用于文本抽取）。其余上下文的胶水语义不变（`5:int`
转换、`f(5:int)` 的参数位置拒绝、整词匹配防标识符续接）。

## 守卫

`tests/lexer/test_dict_literal_type_glue.al`（审计方守卫，未改动）：空格拼写、
标识符值拼写、胶水拼写、普通集合四段断言全过。

## 验证记录（macOS arm64，release 构建，2026-12-19）

- 修复前：守卫 RED（`{1:int} was glued into a set, got set`）。
- 修复后：守卫 PASS；多对胶水字典 `{1:int, 2:str, 3:bool}` 得 3 键 dict；
  浮点键 `{1.5:str}` 为 dict；转换拼写 `5:int` 与集合 `{1, 2, 3}` 不回归。
- 聚焦回归：`bash tests/run.sh --only lexer,dict,basic,parser` 除其他独立
  立案单的 RED 守卫外零失败。
- 平台维度：两台远端主机的 lexer 类目复跑在修复批次 bundle 验证轮执行。

## 审计方验收记录（2026-12-30）

守卫 `tests/lexer/test_dict_literal_type_glue.al` 直跑通过；本树实测 `{-1: int}`、`{-1.5: str}`、`{1: int, -2: str}` 均解析为字典（提交 f5c8945e3）。
