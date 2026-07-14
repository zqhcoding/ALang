# SPEC Test Coverage

This directory contains test cases that validate claims in `A_LANG_SPECIFICATION.md`.
Each testable section of the spec has a corresponding directory structure:

```
tests/SPEC/<chapter>_<name>/<section>_<name>/<subsection>_<name>/test_<purpose>.al
```

## Purpose

- **Validate spec correctness**: Each test verifies that the language behavior matches
  what the spec describes
- **Guard against regressions**: When spec claims are modified, the corresponding test
  must be updated
- **Spec mismatch tracking**: If the implementation disagrees with the spec (test passes
  with spec-expected behavior but implementation does something different), the test is
  kept as-is and a TODO is filed for the mismatch

## Maintenance Rules

1. When `A_LANG_SPECIFICATION.md` is updated, the corresponding SPEC tests must be
   updated in sync
2. Error-test cases match what the spec describes — fix the implementation, not the
   test
3. Non-testable sections (pure reference tables, version info, etc.) are skipped

## Coverage Map

| Spec Chapter | Test Directory | Files |
|---|---|---|
| 1 — 注释 | 1_comments/ | 4 |
| 2 — 字面量 | 2_literals/ | 6 |
| 3 — 变量 | 3_variables/ | 9 |
| 4 — 运算符 | 4_operators/ | 31 |
| 5 — 控制流 | 5_control_flow/ | 17 |
| 6 — 函数 | 6_functions/ | 17 |
| 7 — 类 | 7_class/ | 30 |
| 8 — 数组/列表 | 8_array/ | 30 |
| 9 — 字符串 | 9_string/ | 22 |
| 10 — 字典/映射 | 10_dict/ | 20 |
| 11 — 集合 | 11_set/ | 15 |
| 12 — 模块 | 12_module/ | 24 |
| 13 — 协程 | 13_coroutine/ | 8 |
| 15 — 运算符优先级 | 15_operator_precedence/ | 1 |
| 16.1 — 配对符号 | 16_special_symbols/1_paired/ | 3 |
| 17.3 — Shebang | 17_special_syntax/3_shebang/ | 1 |
| 18 — 其他特性 | 18_other/ | 16 |
| 20 — 字节码缓存 | 20_bytecode_cache/ | 1 |
| 22 — 底层设计与运行时架构 | 22_runtime_architecture/ | 0 (non-testable implementation details) |
| 23 — 版本信息 | 23_version_info/ | 0 (non-testable reference info) |
