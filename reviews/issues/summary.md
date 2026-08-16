# ALang 蓝军测试 Issue 汇总表

> 每发现问题单更新。状态：open / resolved / non-issue / ask。开发者修复后更新 `tofix_issue_N.md`，蓝军回归后刷新状态。

| # | 分类 | 风险 | 状态 | 标题 | 日期 | 测试用例路径 |
|---|------|------|------|------|------|--------------|
| 0 | 语法解析bug | 高 | open | 字符串字面量接收者无法调用方法/访问属性（SPEC §9.6 示例全失败） | 2026-08-16 | tests/operators/test_literal_receiver_method.al |
| 1 | 语法解析bug（静默错误） | 中 | open | 字面量后接下标/切片后缀被静默丢弃或报错 | 2026-08-16 | tests/operators/test_literal_subscript.al |

## 已修复待验证（tofix）

| # | 说明 | tofix 文件 | 状态 |
|---|------|-----------|------|
| — | — | — | — |