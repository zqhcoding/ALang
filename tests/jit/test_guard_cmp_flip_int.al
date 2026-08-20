#!al
# JIT guard regression: single if `i == M` condition flips after trace
# recording, with an INT assignment (isolates GUARD_CMP from type guards).
#
# Regression: with JIT on (default), the `if i == 1500` body was permanently
# skipped after trace recording, so v stays 0 and acc never accumulates the
# flipped phase. The final assert FAILS under default JIT.
# With --jit=disable the interpreter runs correctly and the assert PASSES.
#
# This must pass under default JIT too.
# Tracked: reviews/issues/issue_7_jit_guard_cmp_no_sideexit_20260819.md

n = 3000 : int
v = 0 : int
acc = 0 : int
i = 0 : int
while i < n {
    if i == 1500 {
        v = 5
    }
    acc = acc + v
    i = i + 1
}
# Interpreter: i in [0,1499] -> v=0 (1500 * 0); i in [1500,2999] -> v=5 (1500 * 5)
assert(acc == 7500)
<: acc