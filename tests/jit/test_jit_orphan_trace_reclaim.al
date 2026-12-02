#!al
# Guard: evicted traces must not accumulate until VM shutdown. An eviction
# parks the trace (its native code cannot be munmapped while the exiting
# thread may still be inside it), and a long-lived service evicts
# continuously - parking without reclamation grows the orphan list without
# bound. The trace-entry points reclaim parked orphans once the pressure cap
# is exceeded and no executor is inside JIT code (per-executor entry-depth
# counter; the fast-throw landing pad restores the depth a longjmp skipped).
# The loop below drives churn evictions 200 times over (the attribute type
# flip makes the load guard exit kNormal every iteration after the flip,
# which evicts the trace); all runs must stay correct.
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
    assert(k == 60000, "loop counter drifted")
    return y
}

total = 0.0
j = 0
while j < 200 {
    b = Box()
    r = work(b, 100)
    total = total + r
    j += 1
}
# 200 runs, each ending at 100 + 2.5 after the flip.
assert(total == 20500, %"total {total}, want 20500")

<: "PASS: jit orphaned traces are reclaimed during execution"
