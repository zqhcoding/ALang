#!al
# B5: a container that becomes tracked after a trace was recorded must not
# keep the compiled trace. The observe registration evicts compiled traces
# (SetContainerTracked's transition hook), so the tracked container's
# accesses afterwards go through the observation layer. This file carries a
# loop the JIT can trace, registers an observer mid-run, and asserts the
# observed behavior still matches the interpreter's (events fire after
# registration; the loop result is identical before and after).
#
# Interpreter (--jit=disable) and default JIT must both pass: the eviction
# makes the recorded subscript traces fall back to the observing
# interpreter paths, so the observation layer sees every access either way.

function hotLoop(d) {
    acc = 0
    i = 0
    while i < 6 {
        acc += d["v"]
        i += 1
    }
    return acc
}

events = []
d = {"v": 10}
acc1 = hotLoop(d)
assert(acc1 == 60, "pre-registration loop result")

d.observeWrite(function(c, op, key, nv) {
    events.append(op)
})
d["v"] = 11
assert(events.len == 1, "write observed after registration")

acc2 = hotLoop(d)
assert(acc2 == 66, "post-registration loop result")

<: "PASS container observe trace"

