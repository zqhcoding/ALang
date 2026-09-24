# tofix Issue #83: `and`/`or` 关键字无运算符语义且报错无引导

- **修复**: 2026-09-24
- **对应 issue**: `issue_83_and_or_keyword_guiding_error_20260923.md`
- **状态**: tofix（待蓝军验收）

## 定案与修复

采用 issue 的**方案 (a)**：语言保持无 `and`/`or`（与 §15 优先级表一致，
不进 Ruby 式同义词），仅加引导性错误。

修复（`lang/c/parser/parser.cc`）：

1. `ParseIdentifier`：标识符 token 恰为 `and`/`or` 时报
   `'and' is not an operator; use '&&'`（or 同理指向 `||`），带 caret
   定位；正常编译路径 exit，`SetExitOnParseError(false)`（eval）路径
   throw。裸 `and`/`or` 作表达式起点（`and = 5`、`x = and`）命中此处。
2. `ParseExpr`：完整表达式之后紧随 `and`/`or` 同样引导——覆盖
   `if a and b {`（条件解析停在 `a` 后即返回，原报错
   `expected '{': [Identifier: and]`）、`assert(a and b, "m")`、
   `f(a and b)` 三类审计形态。此前的行为是指向无关 token 的通用错误。

## 定案说明（验收关注点）

- 引导性错误实际上使 `and`/`or` 在**表达式位置**不可用作标识符
  （`and = 5` 编译报错）。审计确认树内 tests/stdlib 无此类命名；
  若确有用户代码以其为变量名，迁移属低成本重命名。词汇层未加关键字，
  §15 注记文档化该取舍（`not` 是关键字而 and/or 不是的不对称保留）。

## SPEC 同步

§4.2（优先级表注记后）补引导说明段：`and`/`or` 非运算符、错误消息
形态、与 `not` 的不对称为刻意取舍。

## 验证记录（红方）

- 守卫 `tests/parser/test_and_or_guiding_error.al` + `.expected` 转正
  （消息锚定 `'and' is not an operator; use '&&'`，位置指向 `and`）。
- `assert(1 and 1, "m")`、`x = 1 and 2` 探针均得引导错误；
  `x = 1 || 2` 正常路径不受影响。
