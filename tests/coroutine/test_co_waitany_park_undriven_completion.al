# Regression (single-worker runtime): a waitAny observer parked via the
# worker result-wait was never re-dispatched when its target completed -
# the DONE bookkeeping drained resultWaiters only under the parallel
# scheduler lock. An observer nobody drove (main parked in its own sleep)
# stayed WAITING forever, and a faulting target with a registered observer
# was miscounted as unobserved (deferred exit fatal). Both runtimes must
# wake parked observers at target completion and treat a registered
# waiter as an observer for the fault accounting.

import time

function Sleepy(ms, tag) {
    time.sleep(ms)
    return tag
}

function Faulty() {
    throw ValueError("boom")
}

function Waiter(targets) {
    idx = waitAny(targets, 5000)
    return idx
}

function FaultWaiter(t) {
    idx = waitAny([t], 5000)
    try {
        r = t.result
        return "no-fault:" + str(r)
    } catch err {
        return "caught:" + type(err).name
    }
}

# Case 1: completion of an undriven observer - main never calls .result
# on the waiter; the rotation must drive the targets and their completion
# must wake the parked observer.
a = co Sleepy(0.15, "a")
b = co Sleepy(0.30, "b")
w = co Waiter([a, b])
time.sleep(0.60)
assert(a.state == "done", "target a completed (got " + a.state + ")")
assert(b.state == "done", "target b completed (got " + b.state + ")")
assert(w.state == "done", "undriven observer finished (got " + w.state + ")")
assert(w.result == 0, "first-completed index (got " + str(w.result) + ")")

# Case 2: faulting target with a registered observer - no deferred fatal
# (the exit stays clean) and the observer catches the fault at .result.
t = co Faulty()
fw = co FaultWaiter(t)
time.sleep(0.30)
assert(fw.state == "done", "fault observer finished (got " + fw.state + ")")
assert(fw.result == "caught:ValueError", "fault delivered catchably (got " + str(fw.result) + ")")

<: "PASS test_co_waitany_park_undriven_completion"
