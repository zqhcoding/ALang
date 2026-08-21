# Issue 8 Developer Fix Handoff — Verification FAILED (ARM64 regression)

- Status: **verification_failed** — x86-64 portion fixed, ARM64 has new regression
- Date: 2026-08-21
- Verifier: blue team (macOS arm64, Apple M4)

## Developer's Claimed Fixes

1. x86 `CompileDivInt`/`CompileModInt` — preserve RAX/RDX/R11 across `idiv`
2. `inlineSkipDepth_` — recognize optimized return instructions (`Inst_LoadLocalReturn`/`Inst_BinaryAddReturn`/`Inst_LoadAttrReturn`)
3. `CompileCallMethodRuntime` (x86 + arm64) — decode raw NaN-boxed int result via `shl 16 / sar 16`
4. `CompileLoadGlobal` (x86 + arm64) — type-aware decode for int/float/ptr/bool
5. `trace_recorder.cc` — `Inst_LoadGlobal` reads actual Slot type; built-in method fallback rejected; `++inlineSkipDepth_` after `CALL_METHOD_RUNTIME`
6. New guards: `test_runtime_method_once.al`, `test_runtime_global_method.al`

## Verification Results

### macOS arm64 (Apple M4, release binary `output/bin/al`)

| Test | Result | Details |
|------|--------|---------|
| `test_inline_threshold_exceed.al` | PASS | exit=0, sum=201750 (original x86 hang — not applicable on ARM64, passes as before) |
| `test_runtime_method_once.al` | **FAIL (new)** | exit=1, `counter.value == 1501` (expected 1500) |
| `test_runtime_global_method.al` | PASS | exit=0, result=1305750 (no side effect, bug invisible) |
| `test_jit_oop_basic.al` | **FAIL (regression)** | exit=1, `sum != 1125750`; was passing in Stage 2 (report line 66) |
| `test_jit_oop_multi_call.al` | **FAIL (regression)** | exit=1, `m.Sum() != 4500`; was passing in Stage 2 (report line 66) |

**Three tests fail on ARM64**, two of which are **pre-existing tests that were passing before
the fix** (confirmed in `reviews/stage2_report.md` line 66: "既有 22 个...均通过"). The fix's
`++inlineSkipDepth_` change allows traces with `CALL_METHOD_RUNTIME` to compile where they
previously aborted (because `Inst_LoadAttr`/`Inst_StoreAttr` in the method body were
untraceable and caused trace abort). On ARM64, the compiled trace then hits the 64-bit
status read bug, causing side-exit on every iteration and duplicating side effects.

### `test_runtime_method_once.al` — Detailed Failure Analysis

**Symptom**: In JIT mode, `counter.value = 1501` (one extra call). Interpreter mode correct
(`counter.value = 1500`). `sum = 186750` is correct in both modes.

**Debug trace** (method prints `value` and `x` for calls #999–#1003):

```
JIT:      call#999 i=8  call#1000 i=9  call#1001 i=0  call#1002 i=1  call#1003 i=1
Interpreter: call#999 i=8  call#1000 i=9  call#1001 i=0  call#1002 i=1  call#1003 i=2
```

Call #1002 and #1003 both have `i=1` (i.e., loop variable `i=1001`). The method is called
**twice** for `i=1001`: once by the JIT (`CALL_METHOD_RUNTIME`) and once by the interpreter
re-execution. The JIT's `sum += result` is reverted by the side-exit; the interpreter's
re-execution adds the correct result — hence `sum` is correct but `value` (side effect) is
incremented twice.

**Pattern**: `n ≤ 1001` → OK (JIT not yet compiled). `n ≥ 1050` → `value = n + 1` (off by
exactly 1). The bug triggers on the first JIT iteration after trace compilation and evicts
the trace; the interpreter then runs the rest correctly.

### Root Cause: ARM64 64-bit Status Read Bug

`JitCallMethodRuntime` (jit_runtime.cc:122) takes `int32_t *status` and writes `*status = 0`
(4-byte store) on success. But `TraceCompilerArm64::CompileCallMethodRuntime`
(trace_compiler_arm64.cc:978) reads the status with a **64-bit load**:

```cpp
emitter_.EmitLdrRegRegImm(Arm64Emitter::X16, Arm64Emitter::SP, kStatusOff);  // LDR X16, [SP, #208] — 8 bytes
emitter_.EmitCmpRegImm(Arm64Emitter::X16, 0);                                // 64-bit compare
emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);                                 // branch if X16 != 0
```

`EmitLdrRegRegImm` uses `kLdrX = 0xF9400000` (64-bit `LDR Xn`), loading 8 bytes. The upper 4
bytes at `[SP + kStatusOff + 4]` are **uninitialized stack garbage**. Even though
`JitCallMethodRuntime` writes `*status = 0` to the lower 4 bytes, the 64-bit `CMP X16, 0`
sees non-zero (upper garbage), `COND_NE` is always true, and the `Bcond` **always branches
to the side-exit stub**.

The side-exit goes to `startPc_` (loop head). The interpreter resumes at the loop head and
**re-executes the entire iteration**, calling the method a second time. The JIT's register
modifications (including `sum += result`) are discarded by the side-exit; only the method's
heap side effect (`value++`) survives.

### Why x86-64 Passes

`TraceCompiler::CompileCallMethodRuntime` (trace_compiler.cc:1259) reads status with
**32-bit DWORD compare**:

```cpp
EmitCmpDwordMemImm(X86Emitter::RSP, -(reserved + 40), 0);  // CMP DWORD PTR [rsp+off], 0 — 4 bytes
emitter_.EmitJcc(0x05, 0);                                  // JNZ -> side exit
```

`EmitCmpDwordMemImm` compares only the lower 4 bytes, so upper garbage is irrelevant. The
`JNZ` only branches when the 32-bit status is non-zero. On success (status=0), it falls
through and the trace continues correctly.

### Impact

- **ARM64 only**: any JIT-compiled loop containing `IR_CALL_METHOD_RUNTIME` where the called
  method has a **side effect** (object attribute mutation, global mutation, I/O) will have
  that side effect **duplicated on the first JIT iteration**. The return value is correct
  (only one result is added to the trace), so pure-function methods are unaffected.
- The trace is evicted after one iteration (side-exit always fires), so the performance is
  also degraded — the JIT effectively degrades to interpreter for these loops.
- x86-64 (Linux, Windows) is **unaffected** — the fix works correctly there.

### Required Fix

In `TraceCompilerArm64::CompileCallMethodRuntime`, zero the full 8-byte status slot before
the `BLR` call, or use a 32-bit load (`LDR W16`) for the status check:

**Option A** (zero before call):
```cpp
// Before BLR:
emitter_.EmitStrRegRegImm(Arm64Emitter::XZR, Arm64Emitter::SP, kStatusOff);  // zero 8 bytes
```

**Option B** (32-bit load):
```cpp
// Add EmitLdr32RegRegImm using kLdrW = 0xB9400000, then:
emitter_.EmitLdr32RegRegImm(Arm64Emitter::X16, Arm64Emitter::SP, kStatusOff);  // LDR W16, zero-extend
```

The same bug pattern should be audited in `CompileLoadGlobal`, `CompileStoreAttr*`,
`CompileStoreAttrFloat`, and any other ARM64 runtime-call path that reads `kStatusOff`
via `EmitLdrRegRegImm` (64-bit) followed by `EmitCmpRegImm`.

## Summary

- Issue #8's x86-64 hang is **genuinely fixed** — `test_inline_threshold_exceed.al` passes
  on all platforms.
- The fix **introduces an ARM64 regression** — `CALL_METHOD_RUNTIME` side-exits on every
  iteration due to a 64-bit vs 32-bit status mismatch, duplicating method side effects.
- The developer only tested on x86-64 (Linux + Windows); the ARM64 path was not exercised
  with side-effect guards.
- `test_runtime_method_once.al` (added by the developer) **catches this regression** on
  ARM64 — the test is correctly designed but fails on the platform the developer didn't test.
