# Issue #78 — SPEC §18.1.5 规则 6 过期：finally 内 return 吞异常已实现

- **分类**: SPEC 文档同步（文档缺陷，非实现缺陷）
- **风险**: 低
- **日期**: 2026-09-23
- **状态**: resolved（2026-09-27 蓝军验收通过，守卫转正；修复提交见 git log）

## 复现测试用例

- `tests/exception/test_finally_edge_cases.al` case 5（既有，**已转正 PASS**）——`SwallowActive() == "swallowed"` 钉死「finally 内 return 吞掉在途异常」为已实现行为。

## 现象

- SPEC §18.1.5 规则 6（行 12932）：「**限制**：`finally` 内 `return` 吞掉未处理异常的语义**未实现**（SPEC 标记为 TODO）」。
- 实现：`lang/c/compiler/compiler.cc` `CompileTry` finally 落地块 + finally 内 return 的编译路径完整实现该语义，且有测试钉住。
- 附带：`tests/exception/test_exception_types.al:4` 头注释仍写 "finally not yet supported"，同样过期（实现早已支持 finally/typed catch/multi-catch，该文件自身后文即在使用）。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §18.1.5 规则 6（行 12932）；对照 §18.1.2（行 12816-12834）与实现。

## 危害

- 文档与实现相反，读者按 SPEC 会误判语言能力边界。

## 修复建议

SPEC §18.1.5 规则 6 改写为定案语义：「finally 内 return 覆盖在途返回值 / 吞掉在途异常（当前缺省行为，显式文档化）」；同步清理 `test_exception_types.al:4` 过期注释（随 tofix 流程）。
