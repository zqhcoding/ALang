#!al
# JIT guard regression: loop-local type mutation (int -> float) mid-loop.
#
# GUARD: JIT GUARD_CMP must side-exit when the
# `if` branch condition flips). With JIT on (default), the `if i == 2000`
# body is permanently skipped after trace recording, so `v` stays int 0 and
# acc never accumulates the float phase; the final assert FAILS.
# With `--jit=disable`, the interpreter runs correctly and the assert PASSES.
#
# This test must pass under default JIT (not only with --jit=disable).
# Tracked: reviews/issues/issue_7_jit_guard_cmp_no_sideexit_20260819.md

n = 3000 : int
v = 0 : int
acc = 0
i = 0 : int
while i < n {
    if i == 2000 {
        v = 0.5
    }
    acc = acc + v
    i = i + 1
}
# Interpreter (--jit=disable): 2000*0 + 1000*0.5 = 500.0
assert(acc == 500.0)
<: acc