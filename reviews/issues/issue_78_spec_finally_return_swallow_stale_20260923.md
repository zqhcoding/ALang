# Issue #78: SPEC §18.1.5 规则 6 过期：finally 内 return 丢弃异常的行为已实现

- 分类: SPEC 文档同步（文档缺陷，不是实现缺陷）
- 风险: 低
- 日期: 2026-09-23
- 状态: resolved。2026-09-27 审计方验收通过，守卫转为通过；修复提交见 git log。

## 复现测试用例

- `tests/exception/test_finally_edge_cases.al` case 5（既有用例，现在 PASS）：`SwallowActive() == "swallowed"` 把「finally 内 return 丢弃在途异常」固定为已实现行为。

## 现象

- SPEC §18.1.5 规则 6（行 12932）仍写着：限制条件，即 `finally` 内 `return` 时丢弃未处理异常的语义未实现，SPEC 把它标为 TODO。
- 实现：`lang/c/compiler/compiler.cc` 的 `CompileTry` 生成了 finally 的收尾块，finally 内 return 的编译路径已经完整实现该语义，并且有测试固定这一行为。
- 附带问题：`tests/exception/test_exception_types.al:4` 的头注释仍写 "finally not yet supported"，同样过期。实现早已支持 finally、typed catch 和 multi-catch，这个文件自身后文就在使用。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §18.1.5 规则 6（行 12932）；对照 §18.1.2（行 12816-12834）与实现。

## 危害

- 文档与实现相反，读者按 SPEC 会误判语言能力的边界。

## 修复建议

SPEC §18.1.5 规则 6 改写为定论语义：finally 内 return 会覆盖在途返回值，或者丢弃在途异常（这是当前缺省行为，需要显式写入文档）。同时清理 `test_exception_types.al:4` 的过期注释（随 tofix 流程）。
