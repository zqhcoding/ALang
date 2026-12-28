# Regression (waitAny park teardown): a worker coroutine parked in waitAny
# (multi-target result-wait) that is CANCELLED must be woken promptly, its
# deadline timer and its registrations in every unfinished target's
# resultWaiters must be disposed, and the targets must still complete
# normally afterwards (a stale waiter entry would dangle or steal their
# completion bookkeeping).

import time

function Sleepy(ms, tag) {
    time.sleep(ms)
    return tag
}

function WaitAnyWorker(a, b) {
    idx = waitAny([a, b], 5000)
    return idx
}

# Both targets must outlive the observation point: a target completing
# before the observer parks would finish the waitAny without any park
# (the single-worker rotation completes the whole wait in one go).
a = co Sleepy(1.0, "a")
b = co Sleepy(5.0, "b")

w = co WaitAnyWorker(a, b)

# Wait until the observer is inside the waitAny wait: parked in the
# multi-target result-wait (parallel runtime) or RUNNING inside the
# intrinsic pump (single-worker runtime, which drives the targets from the
# caller's slice instead of parking).
spins = 0
while w.state != "waiting" && w.state != "running" && spins < 2000000 {
    spins = spins + 1
}
# One read: the target may change state between two attribute reads,
       # and a disjunction over separate reads can observe none of them.
stateNow = w.state
assert(stateNow == "waiting" || stateNow == "running",
       "waitAny observer must be inside the wait, state=" + stateNow)

ok = w.cancel()
assert(ok == true, "cancel accepted on the parked observer")

sawCancel = false
try {
    r = w.wait(2000)
    assert(false, "cancelled observer must fault, got " + str(r))
} catch e {
    assert(type(e).name == "CancelledError", "fault class: " + type(e).name)
    sawCancel = true
}
assert(sawCancel, "CancelledError observed")

# Target a completes normally; target b is cancelled and observed so no
# unobserved-fatal lingers from the teardown.
assert(a.wait(4000) == "a", "target a completed after the observer's cancel")
assert(b.cancel() == true, "target b cancelled")
try {
    b.result
    assert(false, "cancelled target b must fault")
} catch e {
    assert(type(e).name == "CancelledError", "target b fault class: " + type(e).name)
}

<: "PASS test_co_waitany_park_cancel_teardown"
