#!al
# JIT guard: comparison + type mutation in a two-if loop.
#
# This exercises two GUARD_CMP nodes (one on `v > 0`, one on `i == 3000`)
# plus a type mutation of v. Under default JIT this currently PASSES
# (the second `if`'s GUARD_CMP or v's type guard successfully side-exits),
# in contrast to test_guard_type_fail.al where a single `if i == M` with
# no other guard fails. Kept as a positive regression: any
# future change that breaks this two-if path must surface here too.
#
# Tracked context: reviews/issues/issue_7_jit_guard_cmp_no_sideexit_20260819.md

n = 5000 : int
v = 0 : int
count = 0 : int
i = 0 : int
while i < n {
    if v > 0 {
        count = count + 1
    }
    if i == 3000 {
        v = 0.5
    }
    i = i + 1
}
# Interpreter: v==0 until i==3000 -> 0 counts; v==0.5 for i in [3001, 5000)
# -> 1999 counts (i==3000 still sees v==0 because the assign runs AFTER the cmp)
assert(count == 1999)
<: count