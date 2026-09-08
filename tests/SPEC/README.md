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

Counts are `test_*.al` files per chapter directory (refreshed 2026-09-08).

| Spec Chapter | Test Directory | Files | Notes |
|---|---|---|---|
| 概述 | — | 0 | non-testable prose |
| 1 — 注释 | 1_comments/ | 4 | |
| 2 — 字面量 | 2_literals/ | 6 | |
| 3 — 变量 | 3_variables/ | 9 | 3.2 has a single subsection (3.2.1 多重赋值) → 1_multi_assign/ |
| 4 — 运算符 | 4_operators/ | 31 | 4.6.4 (自增/自减写法建议) is style advice, not asserted |
| 5 — 控制流 | 5_control_flow/ | 20 | includes 2_for_in/test_iter_eval_once (5.2.2 evaluate-once) and 3_range_loop (5.2.3) |
| 6 — 函数 | 6_functions/ | 18 | 6.7 has a single subsection (6.7.1) → 7_extern/1_scope/ |
| 7 — 类 | 7_class/ | 29 | |
| 8 — 列表 | 8_list/ | 44 | |
| 9 — 字符串 | 9_string/ | 32 | |
| 10 — 字典/映射 | 10_dict/ | 22 | |
| 11 — 集合 | 11_set/ | 17 | |
| 12 — 模块 | 12_module/ | 44 | 3_native/ dirs numbered per 12.3.0-12.3.14 (0_conventions … 14_cli_args) |
| 13 — 协程 | 13_coroutine/ | 14 | 13.11 协程限制 (negative-claims table) not mirrored |
| 14 — 关键字列表 | — | 0 | non-testable reference tables |
| 15 — 运算符优先级 | 15_operator_precedence/ | 1 | one test covers the chapter |
| 16 — 特殊符号参考 | 16_special_symbols/ | 7 | 1_paired/ mirrors 16.1.1-16.1.9 (7_block_comments covers 16.1.7-16.1.9 together); 16.2-16.11 are symbol reference tables covered functionally by ch4/ch15 |
| 17 — 特殊语法说明 | 17_special_syntax/ | 1 | 17.3 Shebang; 17.1/17.2/17.4 are reference summaries covered by ch1/ch2/ch3 tests |
| 18 — 其他特性 | 18_other/ | 37 | 1_exception/ mirrors 18.1.1-18.1.6; 5_type_inference ↔ 18.5; 6_builtin_functions ↔ 18.6; 8_graph ↔ 18.8; 9_unimplemented = negative-feature lock |
| 19 — 附录：完整示例程序 | — | 0 | runnable samples live in lang/sample/ |
| 20 — 模块字节码缓存 | 20_bytecode_cache/ | 1 | one test covers 20.1-20.6 |
| 21 — 原生模块 | — | 0 | covered by tests/native_module/ + 12_module/3_native/ |
| 22 — 底层设计与运行时架构 | 22_runtime_architecture/ | 0 (non-testable implementation details) | JIT behavior (22.6) covered by tests/jit/ |
| 23 — 版本信息 | 23_version_info/ | 0 (non-testable reference info) | |
| 24 — 环境变量 | 24_env_vars/ | 1 | one test covers 24.1/24.2/24.5/24.6; AL_LOG_* (24.4) covered by C++ UT tests/ut/log/; AL_VM_WATCHDOG (24.3.1) not mirrored |
| 25 — CLI 选项参考 | 25_cli_options/ | 1 | one test covers 25.1-25.4 |
| 26 — 错误消息格式 | 26_error_format/ | 1 | one test covers 26.1-26.4 |
| 27 — 内置异常目录 | 27_exceptions/ | 4 | flat tests cover 27.1-27.8 catalog; 7_native_exception/ mirrors 27.7 |
| 28 — 命名约定 | 28_naming/ | 1 | one test covers 28.1-28.6 |

## Known partial coverage

Only items with a structural reason they cannot be ordinary SPEC .al tests are
listed here.

- **13.11 协程限制** — every claim is an absence ("无 channel", no cancel/send/recv),
  a racy demonstration (non-atomic counter writes), or an implementation-internal
  fact (JIT yield blindness, FILE* sync). None can be positively asserted in a
  green single-file test; the testable positive contracts are covered by
  13_coroutine/8_state and siblings.
- **24.3.1 `AL_VM_WATCHDOG`** — verifying it requires setting the env var before
  process start, running a deliberately hanging child, and asserting the child
  dies. SPEC .al tests cannot spawn the interpreter (no reliable binary path)
  and a self-hanging test would itself time out as FAIL. Harness-level concern.
- **24.4 `AL_LOG_*` 日志配置** — the C++ logger reads AL_LOG_* in a static
  initializer before main() runs, so in-language `os.setEnv` cannot influence
  it. The correct coverage layer is the C++ UT suite tests/ut/log/ (env parsing,
  filtering, rotation, async are all asserted there).
