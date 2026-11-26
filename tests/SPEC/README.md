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
  is recorded as diagnostic output in the guard and tracked in a `reviews/issues/` ticket;
  no pending-work markers are kept in code comments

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
| 20 — 执行管控 | 20_governance/ | 12 | subprocess tests (sys.executable form): 2_default_deny/3_capability_gates/4_no_eval_solo/5_signal_protection/6_native_gate/7_wall_clock_budget/7_1_resource_quotas/8_audit_mode/9_capability_api/9_1_runtime_lowering/10_capability_scan/11_recipes mirror SPEC 20.2-20.11; 20.1 is narrative (threat-model text, not directly testable) |
| 26 — 语言服务（als） | 26_language_server/ | 3 | 1_check covers the §26.1 --check contract; 2_gen_stubs covers --gen-stubs manifests + the --llm bundle; 3_strict_lint covers §26.3.1; formatter red lines are guarded in tests/lsp + tests/ut/lsp |
| 19 — 环境变量 | 19_env_vars/ | 1 | one test covers 19.1/19.2/19.5/19.6; AL_LOG_* (19.4) covered by C++ UT tests/ut/log/; AL_VM_WATCHDOG (19.3.1) not mirrored |
| 21 — 实现架构 | 21_runtime/ | 1 | 7_bytecode_cache/ covers 21.7; rest is non-testable implementation detail, JIT (21.6) covered by tests/jit/ |
| 22 — 原生模块开发（C API） | — | 0 | covered by tests/native_module/ + 16_stdlib_modules/ |
| Part 5 — 参考与附录 | | | |
| 23 — 语法速查 | 23_syntax_reference/ | 9 | 0_reserved_keywords ↔ 23.2 (static/inline silently ignored, const read-only binding); 1_paired/ mirrors 23.3.1-23.3.9 (7_block_comments covers 23.3.7-23.3.9 together); 2_source_encoding ↔ 23.7; 23.1/23.4/23.5/23.6 are reference summaries covered by ch1-ch4 tests |
| 24 — 命名约定 | 24_naming/ | 2 | one test covers 24.1-24.6; 7_canonical_aliases guards the §24.7 non-rejection promise (every non-canonical family member stays legal) |
| 25 — 附录：完整示例程序 | — | 0 | runnable samples live in lang/sample/ |
| 27 — 版本信息 | 25_appendix/ | 0 (non-testable) | version/capability summary only; reserved-keyword behaviors documented in §23.2, tested under 23_syntax_reference/0_reserved_keywords |
| 18 — CLI 与运行方式 | 18_cli/ | 2 | main options test covers 18.1-18.5; run --json / governance / budget flags map to §20 and are guarded in tests/safety + tests/integration + 20_governance/ |

## Known partial coverage

- 20_governance tests each run as a child process (the gate/budget/quota flags are
  CLI state injected by the host): each runs a gated child via os.popen with `2>&1`
  and asserts on the combined stream. Diagnostics render on stderr (§8.2.1),
  so the combined capture is required by the assertions.
- The guiding-error families (for-in separator, catch parens, void/co/output
  aliases, set toList, string repeat) are guarded in tests/error/ by tests that
  pin the message patterns (the SPEC runner asserts exit codes, not message shapes).
- Error-code prefixes ([AL1001]/[AL2001]/[AL3001]) are pinned in
  tests/error/test_error_code_prefix*.al for the same reason.

## Known partial coverage (legacy)

Only items with a structural reason they cannot be ordinary SPEC .al tests are
listed here.

- **14.11 协程限制** — every claim is an absence ("无 channel", no cancel/send/recv),
  a racy demonstration (non-atomic counter writes), or an implementation-internal
  fact (the JIT trace does not observe yield points, FILE* synchronization). None
  can be positively asserted in a green single-file test; the testable positive
  contracts are covered by 14_coroutine/8_state and siblings.
- **19.3.1 `AL_VM_WATCHDOG`** — verifying it requires setting the env var before
   process start, running a deliberately hanging child, and asserting the child
   dies. SPEC .al tests cannot spawn the interpreter (no reliable binary path)
   and a self-hanging test would itself time out as FAIL. This is a harness-level
   concern.
- **19.4 `AL_LOG_*` 日志配置** — the C++ logger reads AL_LOG_* in a static
  initializer before main() runs, so in-language `os.setEnv` cannot influence
  it. The correct coverage layer is the C++ UT suite tests/ut/log/ (env parsing,
  filtering, rotation, async are all asserted there).
