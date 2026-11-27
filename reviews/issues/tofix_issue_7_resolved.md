# Issue 7 Developer Fix Handoff: RESOLVED

- Status: **resolved** (2026-08-21 audit acceptance passed)
- Fix: record the observed branch direction and emit the inverse comparison guard when
  the trace followed the false path.
- Guards: all four former expected-failure files were removed after their tests became
  normal exit-0 tests. The audit team added a 5th guard (`test_guard_cmp_flip_at_record.al`)
  covering the M=1000 recording-time flip scenario (original infinite-loop case).
- Evidence: macOS arm64, Linux x86-64, Windows x64 all verified.

## Audit verification (2026-08-21)

### Guard tests (all exit=0)

| Test | macOS arm64 | Linux x86-64 | Windows x64 | Description |
|------|-------------|--------------|-------------|-------------|
| `test_guard_cmp_flip_int` | 7500 | 7500 | 7500 | int assignment, M=1500 |
| `test_guard_int_to_str` | str/7501 | str/7501 | str/7501 | int→str mutation, M=1500 |
| `test_guard_type_fail` | 500 | 500 | 500 | int→float mutation, M=2000 |
| `test_jit_nested_guard` | 1501 | 1501 | 1501 | nested if, two flip points |
| `test_guard_cmp_evict` | 1999 | 1999 | 1999 | two-if positive regression |
| `test_guard_cmp_flip_boundary` | 99 | 99 | 99 | flip at last iteration (M=n-1) |
| `test_guard_cmp_flip_at_record` **(new)** | 10000 | 10000 | 10000 | M=1000 recording-time flip |

### Comment fix

The audit team fixed an imprecise comment in `trace_recorder.cc`: the `!recordedTrue` branch
uses `startPc_` (loop head) as the side-exit target, not `currentPc_` as the original
comment stated. `startPc_` is the correct choice: the loop head is the safe sync point
where the interpreter's operand stack sits at loop-head depth. Resuming in the middle of
the loop body would leave the operand stack mismatched.
