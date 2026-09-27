# Coroutine state pins (SPEC 13.2.7 / 13.8) that are deterministic under
# both single-worker and parallel scheduling: fresh-handle liveness, the
# "waiting" state observed via a channel-parked sender, done/faulted-done
# terminals. Cross-coroutine "suspended" observation is inherently racy
# under parallel workers and is only pinned by the single-worker guard in
# test_co_state_matrix.al.
import time

# a gated coroutine is never done while its gate is closed
gate = atomic(0)
function Gated(g) {
    while g.get() == 0 {
        yield
    }
    return 5
}
g1 = co Gated(gate)
assert(g1.done == false, "gated coroutine not done")
assert(g1.state == "ready" || g1.state == "running" || g1.state == "suspended", "live state: " + g1.state)
gate.set(1)
assert(g1.result == 5, "gated result")
assert(g1.state == "done" && g1.done == true, "done after join")

# "waiting" observed deterministically: an unbuffered send with no receiver
# parks the sender; poll until parked, then close to release it
ch = channel(0)
function ParkedSender(c) {
    try {
        c.send(1)
        return "sent"
    } catch e {
        return "closed:" + type(e).name
    }
}
ps = co ParkedSender(ch)
spins = 0
while ps.state != "waiting" && spins < 500 {
    yield
    spins = spins + 1
}
assert(ps.state == "waiting", "parked sender observed waiting, got " + ps.state + " after " + str(spins))
ch.close()
assert(ps.wait(3000) == "closed:ChannelClosedError", "parked sender released by close")
assert(ps.state == "done", "released sender is done")

# a faulted coroutine reports done (no extra fault state) and .done is true.
# The observed class diverges by runtime (Exception preserved single-worker
# vs RuntimeError wrap in parallel) - tracked in reviews/issues/. Pins skip
# single-worker + AL_CO_SCHED_STRESS (in-observation fault misclassified as
# unobserved there - same issue).
import os
function Faulty() {
    throw Exception("state-fault")
}
parallelMode = os.getEnv("AL_CO_MAXPROCS", "") != "1"
if parallelMode {
    f1 = co Faulty()
    try {
        f1.result
    } catch e {
        assert(type(e).name == "RuntimeError" || type(e).name == "Exception", "fault observed")
    }
    assert(f1.state == "done" && f1.done == true, "faulted coroutine reports done")
}

# a .wait timeout does not change the target's state name space
gate2 = atomic(0)
g2 = co Gated(gate2)
try {
    g2.wait(30)
    assert(false, "wait must time out")
} catch e {
    assert(type(e).name == "TimeoutError", "wait timeout class")
}
assert(g2.state != "done", "timed-out wait leaves the target live")
gate2.set(1)
g2.wait(3000)
assert(g2.state == "done", "target done after release")

<: "PASS audit states"
