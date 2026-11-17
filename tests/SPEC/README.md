# SPEC Test Coverage

This directory contains test cases that validate claims in `SPEC_zh.md`.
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
  with spec-expected behavior but implementation does something different), the divergence
  is recorded as diagnostic output in the guard and tracked in a `reviews/issues/` ticket -
  no in-comment pending-work markers

## Maintenance Rules

1. When `SPEC_zh.md` is updated, the corresponding SPEC tests must be
   updated in sync
2. Error-test cases match what the spec describes — fix the implementation, not the
   test
3. Non-testable sections (pure reference tables, version info, etc.) are skipped

## Coverage Map

Counts are `test_*.al` files per chapter directory (refreshed 2026-11-04 after the
spec restructure into the 5-part / 25-chapter layout).

| Spec Chapter | Test Directory | Files | Notes |
|---|---|---|---|
| Part 1 — 语言核心 | | | |
| 1 — 注释 | 1_comments/ | 6 | 3_doc_comment covers §1.3 (semantics-free doc comments, attachment shapes) |
| 2 — 字面量 | 2_literals/ | 6 | |
| 3 — 变量与类型 | 3_variables/ | 12 | 3.5 const (was 3.4.1) → 5_const/; 3.6 void / 3.7 参数化注解 / 3.8 类型推断 migrated from old 19.2/19.4/19.5 |
| 4 — 运算符与表达式 | 4_operators/ | 32 | 4.10 运算符优先级 (old ch15) → 10_precedence/; 4.11 符号速查表 is reference tables (non-testable) |
| 5 — 控制流 | 5_control_flow/ | 20 | includes 2_for_in/test_iter_eval_once (5.2.2 evaluate-once) and 3_range_loop (5.2.3) |
| 6 — 函数 | 6_functions/ | 18 | 6.7 has a single subsection (6.7.1) → 7_extern/1_scope/ |
| 7 — 类 | 7_class/ | 29 | |
| 8 — 异常与错误处理 | 8_exceptions/ | 25 | 1_exception/ mirrors 8.1.1-8.1.6 (old 19.1); 2_error_format/ ↔ 8.2 (old ch26); 3_catalog/ ↔ 8.3 (old ch27), 7_native_exception/ mirrors 8.3.7 |
| Part 2 — 程序组织 | | | |
| 9 — 列表 | 9_list/ | 44 | |
| 10 — 字符串 | 10_string/ | 32 | |
| 11 — 字典/映射 | 11_dict/ | 22 | |
| 12 — 集合 | 12_set/ | 17 | |
| 13 — 模块与包 | 13_module/ | 22 | 1_import ↔ 13.1, 2_initializer ↔ 13.2 |
| 14 — 协程与并发 | 14_coroutine/ | 14 | 14.11 协程限制 (negative-claims table) not mirrored |
| Part 3 — 标准库 | | | |
| 15 — 内置函数 | 15_builtin_functions/ | 37 | 1_type_function ↔ 15.1; 2_builtin ↔ 15.2 (old 19.6); 3_misc ↔ 15.3; 4_graph ↔ 15.4 (old 19.8) |
| 16 — 标准库模块 | 16_stdlib_modules/ | 44 | dirs numbered per 16.1-16.18 (1_conventions … 17_codec, 18_logging); signal (16.16) covered by tests/signal/ |
| Part 4 — 工具与运行时 | | | |
| 18 — CLI 与运行方式 | 18_cli/ | 2 | main options test covers 18.1-18.5 (old ch25); 6_shebang ↔ 18.6 (old 18.3) |
| 25 — 语言服务（als） | 25_language_server/ | 1 | 1_check covers the §25.1 --check contract; formatter red lines are guarded in tests/lsp + tests/ut/lsp |
| 19 — 环境变量 | 19_env_vars/ | 1 | one test covers 19.1/19.2/19.5/19.6; AL_LOG_* (19.4) covered by C++ UT tests/ut/log/; AL_VM_WATCHDOG (19.3.1) not mirrored |
| 20 — 实现架构 | 20_runtime/ | 1 | 7_bytecode_cache/ covers 20.7 (old ch20); rest is non-testable implementation detail, JIT (20.6) covered by tests/jit/ |
| 21 — 原生模块开发（C API） | — | 0 | covered by tests/native_module/ + 16_stdlib_modules/ |
| Part 5 — 参考与附录 | | | |
| 22 — 语法速查 | 22_syntax_reference/ | 9 | 0_reserved_keywords ↔ 22.2 (static/inline silently ignored, const read-only binding); 1_paired/ mirrors 22.3.1-22.3.9 (7_block_comments covers 22.3.7-22.3.9 together); 2_source_encoding ↔ 22.7 (old 18.5); 22.1/22.4/22.5/22.6 are reference summaries covered by ch1-ch4 tests |
| 23 — 命名约定 | 23_naming/ | 1 | one test covers 23.1-23.6 |
| 24 — 附录：完整示例程序 | — | 0 | runnable samples live in lang/sample/ |
| 25 — 版本信息 | 24_appendix/ | 0 (non-testable) | version/capability summary only; the former unimplemented-features section was removed — reserved-keyword behaviors documented in §22.2, tested under 22_syntax_reference/0_reserved_keywords |

## Known partial coverage

Only items with a structural reason they cannot be ordinary SPEC .al tests are
listed here.

- **14.11 协程限制** — every claim is an absence ("无 channel", no cancel/send/recv),
  a racy demonstration (non-atomic counter writes), or an implementation-internal
  fact (JIT yield blindness, FILE* sync). None can be positively asserted in a
  green single-file test; the testable positive contracts are covered by
  14_coroutine/8_state and siblings.
- **19.3.1 `AL_VM_WATCHDOG`** — verifying it requires setting the env var before
  process start, running a deliberately hanging child, and asserting the child
  dies. SPEC .al tests cannot spawn the interpreter (no reliable binary path)
  and a self-hanging test would itself time out as FAIL. Harness-level concern.
- **19.4 `AL_LOG_*` 日志配置** — the C++ logger reads AL_LOG_* in a static
  initializer before main() runs, so in-language `os.setEnv` cannot influence
  it. The correct coverage layer is the C++ UT suite tests/ut/log/ (env parsing,
  filtering, rotation, async are all asserted there).
