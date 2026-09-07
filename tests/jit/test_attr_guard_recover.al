#!al
# Locks the currently-correct recovery path for an inlined attr load whose
# type guard fires mid-trace (audit M-4 control group).
#
# Shape: the flip (f: int -> float at n == 3000) is performed by the
# interpreted fallback call so it lands after the trace was compiled; the
# int-typed inlined Get() load then reads a float slot and deopts. For a
# no-arg LoadLocalCallMethodImm call the resume lands on the call itself —
# the receiver comes from vars (no stack pop) and the call pushes its result,
# so the recovery is exact: no replayed increments, no corrupted values.
#
# The safe-resume-pc fix must keep this shape exact (this is the control
# group for test_deopt_replay_state.al, where the argc=1 sibling corrupts k).
class Box {
    f = 0
    n = 0
    function Get() { return self.f }
    function Flip() {
        if self.n != 3000 { self.n = self.n + 1 } else { self.f = 2.5 }
    }
}
function work(b) {
    k = 0
    y = 0
    i = 0
    while i < 60000 {
        b.Flip()
        k += 1
        y = b.Get()
        i += 1
    }
    assert(k == 60000)
    return y
}
b = Box()
r = work(b)
assert(r == 2.5)
<: "attr guard recovery test passed"
