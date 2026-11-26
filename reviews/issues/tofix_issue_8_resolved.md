# Issue 8 Developer Fix Handoff — RESOLVED (ARM64 regression fixed)

- Status: **resolved** (2026-08-21, accepted on all three platforms)
- Fix commit: `6344e9e` — `fix(jit/arm64): use 32-bit LDR for int32_t status in CompileCallMethodRuntime`
- Verifier: blue team (macOS arm64, Linux x86-64, Windows x64)

## Developer's Fixes (e3433a21)

1. x86 `CompileDivInt`/`CompileModInt` — preserve RAX/RDX/R11 across `idiv`
2. `inlineSkipDepth_` — recognize optimized return instructions
3. `CompileCallMethodRuntime` (x86 + arm64) — decode raw NaN-boxed int result
4. `CompileLoadGlobal` (x86 + arm64) — type-aware decode for int/float/ptr/bool
5. `trace_recorder.cc` — `Inst_LoadGlobal` reads actual Slot type; built-in method fallback rejected
6. New guards: `test_runtime_method_once.al`, `test_runtime_global_method.al`

## ARM64 Regression (6344e9e)

The initial fix (e3433a21) introduced an ARM64 regression: `EmitLdrRegRegImm` (64-bit
`LDR X16`) read `int32_t* status`, upper 32 bits were uninitialized garbage, causing
`CMP X16,0` to always be NE and `Bcond COND_NE` to always side-exit. Method side effects
were duplicated on the first JIT iteration.

**Fix**: Added `EmitLdrWRegRegImm` (kLdrW = 0xB9400000, 4-byte `LDR Wt`) in arm64_emitter
and used it for status read. `LDR Wt` zero-extends to `Xt`, so the existing 64-bit
`CMP X16,#0` remains correct.

## Verification Results (2026-08-21)

### macOS arm64 (Apple M4)

| Test | Result | Details |
|------|--------|---------|
| `test_runtime_method_once.al` | PASS | exit=0, value=1500 (was 1501, fixed) |
| `test_jit_oop_basic.al` | PASS | exit=0, sum=1125750 (was crashing, fixed) |
| `test_jit_oop_multi_call.al` | PASS | exit=0, sum=4500 (was crashing, fixed) |
| Full JIT suite | 33/33 | all pass |
| Main suite | 436/437 | only mem_suite fluctuating (known) |
| Benchmark correctness | all pass | all ALang outputs match C reference |

### Linux x86-64 (Deepin)

| Test | Result |
|------|--------|
| Full JIT suite | 33/33 pass |

### Windows x64 (Win11)

| Test | Result |
|------|--------|
| Full JIT suite | 33/33 pass |
| Build | success (MSVC 2022, ASan) |

## Audit: Remaining 64-bit status reads

Two other `EmitLdrRegRegImm(X16,...)` uses in `trace_compiler_arm64.cc` (lines 436, 630)
read full 64-bit `Slot` unions for NaN-tag type guards — not `int32_t status`. No action needed.
