# ALang 蓝军测试 Issue 汇总表

> 每发现问题单更新。状态：open / resolved / non-issue / ask。开发者修复后更新 `tofix_issue_N.md`，蓝军回归后刷新状态。

| # | 分类 | 风险 | 状态 | 标题 | 日期 | 测试用例路径 |
|---|------|------|------|------|------|--------------|
| 0 | 语法解析bug | 高 | **tofix**（已修复待验收） | 字符串字面量接收者无法调用方法/访问属性（SPEC §9.6 示例全失败） | 2026-08-16 | tests/operators/test_literal_receiver_method.al |
| 1 | 语法解析bug（静默错误） | 中 | **tofix**（已修复待验收） | 字面量后接下标/切片后缀被静默丢弃或报错 | 2026-08-16 | tests/operators/test_literal_subscript.al |
| 2 | 虚拟机运行时bug（异常×协程） | 高 | **tofix**（已修复待验收） | 裸 rethrow 跨协程 slice 边界丢失异常值（catch 变量变 Invalid） | 2026-08-17 | tests/exception/test_rethrow_loop.al |
| 3 | 语法解析健壮性（SEGV） | 高 | **tofix**（已修复待验收） | 后缀 `<:`（`expr <:`）触发编译器 SEGV（null value 未防御） | 2026-08-17 | tests/error/test_postfix_cout_reject.al |
| 4 | 错误信息质量 | 低 | **tofix**（已修复待验收） | `.len()` 方法调用报误导性 "unknown array method 'len'" | 2026-08-17 | tests/error/test_array_method_len_call.al |
| 5 | 字符串方法bug（v0.2回归） | 高 | **tofix**（HEAD 已含正确实现，已验证待验收） | `str.rFind` 传参错误导致永远返回 -1，连锁破坏 logging 层级 + SPEC find/naming/builtin 5 个测试 | 2026-08-17 | tests/SPEC/9_string/6_methods/4_find/test_str_find.al 等 |

## 已修复待验证（tofix）

| # | 说明 | tofix 文件 | 状态 |
|---|------|-----------|------|
| 0 | 重构 ParseCallAndAttribute 统一字面量后缀处理（Issue 0/1 同根因） | tofix_issue_0.md | 待蓝军回归 |
| 1 | 同上（字面量下标/切片后缀转正） | tofix_issue_1.md | 待蓝军回归 |
| 2 | HeapFrame 持久化 thrownValue 跨协程 slice + GC 四路径清理 | tofix_issue_2.md | 待蓝军回归 |
| 3 | ParseStdCinCout 空表达式防御（消除 SEGV） | tofix_issue_3.md | 待蓝军回归 |
| 4 | HandleArrayMethod 增加 len/length 属性提示分支 | tofix_issue_4.md | 待蓝军回归 |
| 5 | 核验 HEAD 已含正确 rfind 实现（5 个受影响测试全部 PASS） | tofix_issue_5.md | 待蓝军回归 |

## 已验收（resolved）

> 待蓝军回归后由报告者刷新此区。
