# 185 — [vm/co] wait-drive depth cap not ASan-aware: guard-page SIGBUS instead of a catchable error

## Category
VM / coroutine scheduler / diagnostic-build robustness

## Risk
中 — only the ASan build is affected (release/debug keep the calibrated cap), but the failure mode
is the worst kind: silent guard-page SIGBUS with truncated forensics, i.e. exactly the shape the
wait-chain test was written to forbid.

## Date
2026-10-14

## Status
FIXED (same day) — `kDefaultMaxWaitDriveDepth` is build-type aware now: 24 under ASan, 64 otherwise.

## Observed behavior (measured)
`AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_wait_chain_native_stack.al` on the ASan
build died with SIGBUS in 4/4 runs (plus 1/1 on the clean pre-refactor tree, so unrelated to the
memdbg decoupling):

- `[CRASH] why: SIGBUS`, fault addr `0x16d28bff8` / `0x16b5e7ff8` / `0x16f55fff8` / `0x16f4ebff8` —
  in every case exactly 8 bytes below a page boundary (the stack guard page), fault pc inside
  `VM::SpawnCoroFromStack` (+1092), reached through `InstCoEl` while ~64 nested
  `HandleCoroMethod -> RunCoroUntilDone -> RunCoroSlice` pump levels were pinned (the 64-frame
  abort backtrace is truncated mid recursion).
- Main + single-worker rounds of the same suite passed; only the stress round (micro-slices force
  real nested pumps instead of inline slice completion) hit the overflow.

## Impact
Under ASan, a deep `co X(); X.wait()` chain dies on the guard page at nesting depth ~64 instead of
raising the catchable "coroutine wait chain too deep" RuntimeError the guard exists to provide. The
suite stress round failed on `test_co_wait_chain_native_stack.al` (cross-round inconsistency:
fail in stress, pass in main/single-worker).

## Root-cause direction
`kDefaultMaxWaitDriveDepth = 64` was calibrated against non-ASan frames (~90 KB/level, 8 MB main
stack, ~2.5 MB headroom). ASan inflates the pump frames (per-local redzones, fake-stack frames) well
past that calibration, so the 64th level itself overruns the stack before the entry check can throw.
Stress scheduling is the only mode that prevents inline slice completion, which is why only that
round nests deeply enough to expose it.

## Fix
Build-type aware default cap in `lang/c/vm/vm.h` (`LANG_ASAN_ACTIVE -> 24`, else 64); explicit
`AL_CO_WAIT_CHAIN_DEPTH` still overrides. Verified: 5/5 stress runs PASS on the ASan build, and the
focused `gc,coroutine` suite (3 rounds incl. stress) is fully green.

## Reproduction
```
PYTHON_BIN=/opt/homebrew/bin/python3 bash build.sh -A -i
AL_CO_SCHED_STRESS=on timeout 60 output/bin/al tests/coroutine/test_co_wait_chain_native_stack.al
```
Pre-fix this exits 139 (SIGBUS) deterministically; post-fix it prints PASS.
