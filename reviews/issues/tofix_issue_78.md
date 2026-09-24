# tofix Issue #78: SPEC §18.1.5 规则 6 过期——finally 内 return 吞异常已实现

- **修复**: 2026-09-24
- **对应 issue**: `issue_78_spec_finally_return_swallow_stale_20260923.md`
- **状态**: tofix（待蓝军验收）

## 修复内容

纯文档同步（issue 归类：文档缺陷，非实现缺陷）：

1. **SPEC §18.1.5 规则 6** 改写为定案语义：「finally 内 return 的
   定案语义：覆盖在途返回值 / 吞掉在途异常（当前缺省行为，显式文档
   化）」，并标注回归钉位置（`tests/exception/test_finally_edge_cases.al`
   case 5，`SwallowActive() == "swallowed"`）。删除「未实现（TODO）」
   过期表述。
2. **`tests/exception/test_exception_types.al`** 头注释
   "finally not yet supported" → "all supported"（该文件自身后文即在
   使用 finally/typed catch/multi-catch）。

实现无改动（行为早已存在并有测试钉住）。

## 验证记录（红方）

- `tests/exception/test_finally_edge_cases.al` 与
  `tests/exception/test_exception_types.al` 全绿（finally 四路径 +
  吞异常语义保持不变）。
