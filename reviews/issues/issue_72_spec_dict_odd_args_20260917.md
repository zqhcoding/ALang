# Issue #72: SPEC 自相矛盾：dict() 奇数参数的错误类型（TypeError vs ValueError）

- **分类**: SPEC 文档同步（实现无缺陷）
- **日期**: 2026-09-17
- **状态**: resolved。2026-09-18 SPEC 修订合入 facde1e6；2026-09-19 审计方验收通过，SPEC §18.6 已统一为 TypeError，见 tofix_issue_72_resolved.md
- **风险等级**: 低

## 现象

SPEC 内部两处矛盾：

- §18.6 概览表（A_LANG_SPECIFICATION.md:12720）：
  `dict(k, v, ...)` 「参数数量必须为偶数，否则 `TypeError`」
- §18.6 集合构造异常清单（12820）：「`dict` 奇数参数：`ValueError`」

实现实测抛 TypeError（`dict() requires even number of arguments`），
与 12720 一致，与 12820 矛盾。

## 复现测试用例

- `tests/builtin/test_dict_ctor.al:30–43`（既有用例；断言奇数参数抛错，但未校验错误类型）

## SPEC 引用

- 12720 vs 12820（同一节内矛盾）。

## 源码证据

- `lang/c/vm/vm.cc` `IntrinsicType_dict` 参数校验抛 `TypeError`。

## 危害

低：判断标准自相矛盾，会误导后续的测试与实现核对。

## 修复方案建议

按实现把 12820 修订为 `TypeError`。实现是合理的：参数数量错误归 TypeError，
与 §18.6 头注「类型/参数错误时抛 TypeError」一致。本单属于 SPEC 文档同步，
按惯例审计方不修改 SPEC（issue #15 确立的模式：由所有者修订）。
