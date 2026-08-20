#!al
# JIT guard regression: flip point at the LAST iteration (i == n-1), after
# trace has been recording the not-taken path for the whole loop body.
#
# Verifies GUARD_CMP side-exit behavior when the branch
# condition flips only on the final iteration. Under default JIT the body
# must still execute exactly once.
#
# Interpreter (--jit=disable): the final iteration (i == 1999) enters the if
# body once -> v = 99.
# Under default JIT this must pass (the boundary/side-exit guards must fire).
# Tracked: reviews/issues/issue_7_jit_guard_cmp_no_sideexit_20260819.md

n = 2000 : int
v = 0 : int
i = 0 : int
while i < n {
    if i == n - 1 {
        v = 99
    }
    i = i + 1
}
assert(v == 99)
<: v