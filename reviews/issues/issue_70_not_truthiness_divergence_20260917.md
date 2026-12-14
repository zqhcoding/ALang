# Issue #70: `not` 运算符真值域与条件真值分叉（字符串被拒）

- **分类**: VM / 语义一致性
- **日期**: 2026-09-17
- **状态**: **resolved**（2026-09-18 开发方修复合入 8fde977a；2026-09-19 审计方验收通过，守卫转正，见 tofix_issue_70_resolved.md）
- **风险等级**: 中低

## 现象

真值判断三套口径：

| 上下文 | str | 容器 | 载体 |
|---|---|---|---|
| `bool(x)` | 空串 false，非空 true | 空容器 false | 全支持 |
| `if x` / `&&` / `\|\|` | 空串 false，非空 true | **TypeError**（阶段 5 钉定契约） | InstJumpFalse |
| `not x` / `!x` | **TypeError**（任何字符串） | TypeError | InstUnaryNot |

```al
if "" { } else { }   # 正常（falsy）
not ""               # TypeError: unary not only supports bool, int or float
bool("")             # false（正常）
```

`not x` 与条件上下文对同值给出不一致结果：`s = ""` 时 `if s` 走 falsy 分支，
而 `not s` 直接抛错。SPEC §4.5.3 声明 not/! 为逻辑非且与条件语义同源。

## 复现测试用例

- `tests/operators/test_not_truthiness.al`（当前 RED，预期失败守卫）
  断言 `not "" == true`、`not "a" == false`。

## SPEC 引用

- §4.5.3（798）：not/! 功能完全等价；
- §4.5.4 短路求值（条件真值同源）；
- §18.6（12778）bool() 真值表（含空容器 → false）。

## 源码证据

- `lang/c/vm/vm.h:3572–3594`（`UNARY_NOT_OP` / InstUnaryNot）：仅 bool/void/
  int/float，其余 TypeError；
- 对照条件路径 `InstJumpFalse`（`lang/c/vm/vm.cc:12140+`）：额外支持
  str-by-byteLen/bytes/type/exception 等（容器显式拒绝——阶段 5
  `tests/control_flow/test_condition_truthiness.al` 已将其固定为契约）；
- `bool()`（`vm.cc:8716` 区）：容器真值全支持。

## 危害

低危：惯用写法 `if not s:` 在任何字符串上直接编译后抛错，报错信息
（`got: ` 空串渲染）也不指明可用替代。

## 修复方案建议

最小修复：InstUnaryNot 复用 InstJumpFalse 的真值判定（str/bytes 支持），
使 `not x` ≡ 条件真值取反。容器在条件上下文被拒为既定契约（见上），
`not` 对容器维持 TypeError 与条件一致；是否统一 `bool()`/条件/`not` 三者
（空容器真值化）为 spec-ambiguous，提请所有者定论（见阶段 6 报告 A5）。
