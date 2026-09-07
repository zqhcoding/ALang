#!al
# M-4 repro (audit): a mid-trace type transition on an attribute read through
# an INLINED method fires the load's side exit, and the resume point replays
# the already-committed statements between the loop head and the deopt point.
#
# Shape: `k += 1` commits before the inlined GetAdd call; the type flip
# (f: int -> float at n == 3000) is performed by the interpreted fallback call
# so it lands AFTER the trace was compiled; the int-typed inlined load then
# reads a float slot, the load helper flags status, and the side exit resumes
# mid-body. The interpreter re-executes the loop tail including `k += 1`,
# which the compiled trace had already applied for the deopt iteration.
#
# RED at commit time: the JIT run fails assert(k == 60000) — k was observed
# at 60001 (one replayed increment). Green after the safe-resume-pc fix:
# SideExit.pc must never resume at or after a committed mutation that
# precedes the guard point.
class Box {
    f = 0
    n = 0
    function GetAdd(o) { return self.f + o }
    function Flip() {
        if self.n != 3000 { self.n = self.n + 1 } else { self.f = 2.5 }
    }
}
function work(b, a) {
    k = 0
    y = 0
    i = 0
    while i < 60000 {
        b.Flip()
        k += 1
        y = b.GetAdd(a)
        i += 1
    }
    assert(k == 60000)
    return y
}
b = Box()
r = work(b, 100)
assert(r == 102.5)
<: "deopt replay-state test passed"
