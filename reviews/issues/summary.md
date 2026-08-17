# ALang 蓝军测试 Issue 汇总表

> 每发现问题单更新。状态：open / resolved / non-issue / ask。开发者修复后更新 `tofix_issue_N.md`，蓝军回归后刷新状态。

| # | 分类 | 风险 | 状态 | 标题 | 日期 | 测试用例路径 |
|---|------|------|------|------|------|--------------|
| 0 | 语法解析bug | 高 | open | 字符串字面量接收者无法调用方法/访问属性（SPEC §9.6 示例全失败） | 2026-08-16 | tests/operators/test_literal_receiver_method.al |
| 1 | 语法解析bug（静默错误） | 中 | open | 字面量后接下标/切片后缀被静默丢弃或报错 | 2026-08-16 | tests/operators/test_literal_subscript.al |
| 2 | 虚拟机运行时bug（异常×协程） | 高 | open（修复方案已附） | 裸 rethrow 跨协程 slice 边界丢失异常值（catch 变量变 Invalid） | 2026-08-17 | tests/exception/test_rethrow_loop.al |
| 3 | 语法解析健壮性（SEGV） | 高 | open（修复方案已附） | 后缀 `<:`（`expr <:`）触发编译器 SEGV（null value 未防御） | 2026-08-17 | tests/error/test_postfix_cout_reject.al |
| 4 | 错误信息质量 | 低 | open | `.len()` 方法调用报误导性 "unknown array method 'len'" | 2026-08-17 | tests/error/test_array_method_len_call.al |
| 5 | 字符串方法bug（v0.2回归） | 高 | open（修复方案已附） | `str.rFind` 传参错误导致永远返回 -1，连锁破坏 logging 层级 + SPEC find/naming/builtin 5 个测试 | 2026-08-17 | tests/SPEC/9_string/6_methods/4_find/test_str_find.al 等 |

## 已修复待验证（tofix）

| # | 说明 | tofix 文件 | 状态 |
|---|------|-----------|------|
| — | — | — | — |