# Issue 474: [语言演进/中] 主流有而 ALang 缺失的语法/库族

- **分类**: 语言演进（能力缺口汇总单）。缺口清单（非缺陷）。
- **风险**: 中。生态成熟度。
- **日期**: 2026-12-10
- **状态**: open

## 缺口清单（审计确认）

语法：switch/match 模式匹配、`in` 成员运算符、`?.`/`??`/elvis、`**` 幂、`*args`/`**kwargs`、推导式、元组与 `a, b = b, a` 惯用法、f-string 格式说明符、raw string、标签 break/continue、for-else。
标准库：random 完整族、日期解析（strptime/datetime）、base64、hash/digest、uuid、csv/toml/yaml、压缩、sqlite、测试框架、websocket。

## 修复方向

逐项登记排期；优先级建议：in 运算符 > switch/match > *args > 测试框架 > random 族 > 日期解析 > 其余。
