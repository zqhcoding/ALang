# Issue #83 — `and`/`or` 关键字无运算符语义且报错无引导（DX 缺口）

- **分类**: 解析器诊断质量 / 语言设计观察
- **风险**: 低
- **日期**: 2026-09-23
- **状态**: resolved（2026-09-27 蓝军验收通过，守卫测试转为通过；修复提交见 git log）

## 复现测试用例

- `tests/parser/test_and_or_guiding_error.al` + `.expected` — **RED 守卫**（固定的期望引导性错误消息；当前实现只给通用消息）。

## 现象

`and`/`or` 不是 ALang 运算符（SPEC §15 逻辑运算符为 `&&`/`||`；`lang/c/parser/expr.h:41-59` MatchAnd/MatchOr 仅匹配 `OpId_LogicalAnd/Or`）。但用户写出 Python 风格代码时诊断完全误导：

| 写法 | 实际报错 |
|---|---|
| `if a and b { }` | `invalid if statement, expected '{': [Identifier: and]` |
| `assert(a and b, "m")` | `can not handle token: [Separator: ,]` |
| `f(a and b)` | `can not handle token: [Separator: )]` |

均未指出真实问题（`and` 不是运算符，应用 `&&`）。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §15 运算符优先级表（行 12381-12395）：逻辑运算符只有 `&&`/`||`；一元运算符里有 `not` 关键字。`not` 有关键字地位而 `and`/`or` 没有，这种不对称容易诱发混用。

## 源码证据

- `lang/c/parser/expr.h:41-59`；`lang/c/parser/parser.cc:2296-2325`（ParseModule 语句级回退报错，无 `and`/`or` 特判引导）。

## 危害

- Python/伪代码背景的用户高频踩坑；错误信息指向无关的 token，排查成本高。

## 修复建议

词法/语句层把裸的 `and`/`or` 标识符特判为引导性错误：`'and' is not an operator; use '&&'`（`or` 同理）。定案二选一：(a) 保持不支持 `and`/`or`（与 SPEC 一致），只加引导；(b) 支持 `and`/`or` 作为 `&&`/`||` 的同义写法（Ruby 模式，需要进 §15 优先级表）。守卫用例按定案结果调整并转为通过。
