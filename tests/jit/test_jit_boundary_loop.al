#!al
# JIT boundary loop: guards at loop boundaries (i == 0, i == n-1) plus a
# hot-loop counter. Exercises GUARD_CMP at the extreme first/last iterations
# and a loop-local counter that stays int throughout.
#
# Interpreter (--jit=disable): first iteration (i==0) sets first=1; the
# boundary guard i == n-1 sets last=1 on the final iteration.
# Under default JIT this must pass (the boundary/side-exit guards must fire).
# Tracked: reviews/issues/issue_7_jit_guard_cmp_no_sideexit_20260819.md

n = 1500 : int
first = 0 : int
last = 0 : int
i = 0 : int
while i < n {
    if i == 0 {
        first = 1
    }
    if i == n - 1 {
        last = 1
    }
    i = i + 1
}
assert(first == 1)
assert(last == 1)
<: first
<: last