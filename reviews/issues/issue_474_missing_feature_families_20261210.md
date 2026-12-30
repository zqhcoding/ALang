# Issue 474: [语言演进/中] 主流有而 ALang 缺失的语法/库族

- **分类**: 语言演进（能力缺口汇总单）。缺口清单（非缺陷）。
- **风险**: 中。生态成熟度。
- **日期**: 2026-12-10
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-21 开发方实现标准库五项，待审计方验收，见 `reviews/issues/tofix_issue_474.md`）。原状态记录：open（2026-12-20 甄别：标准库五项采纳本轮实施，语法类不做，见文末甄别结论）

## 缺口清单（审计确认）

语法：switch/match 模式匹配、`in` 成员运算符、`?.`/`??`/elvis、`**` 幂、`*args`/`**kwargs`、推导式、元组与 `a, b = b, a` 惯用法、f-string 格式说明符、raw string、标签 break/continue、for-else。
标准库：random 完整族、日期解析（strptime/datetime）、base64、hash/digest、uuid、csv/toml/yaml、压缩、sqlite、测试框架、websocket。

## 修复方向

逐项登记排期；优先级建议：in 运算符 > switch/match > *args > 测试框架 > random 族 > 日期解析 > 其余。

## 2026-12-20 甄别结论（需求方裁定）

采纳（需求方确认，本轮实施）：time.strptime/mkTime（日期解析）、digest 模块
（md5/sha1/sha256/sha512/hmacSha256/hmacSha512）、codec 增 base64/hex、uuid 模块
（v4/parse/format）、random 模块（seed/int/float/bytes/choice/shuffle）。
保留（现有语法可满足，不做）：switch/match、in 运算符、`?.`/`??`、`**`、
*args/kwargs、推导式、元组交换、f-string 格式说明符（format(x, spec) 已有）、
raw string、标签 break/continue、for-else、运算符重载（明文不做）、泛型。
登记待排期（不在本轮）：测试框架、websocket、csv/toml/yaml、压缩、sqlite。
