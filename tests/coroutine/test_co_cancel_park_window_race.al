# Regression: a cancel landing while the target is RUNNING was deferred
# indefinitely when that same slice then parked - cancel() only force-wakes
# a coroutine already in CORO_WAITING, and no park path re-checks the flag,
# so a park published after the cancel stays parked until its own operation
# completes (forever, for a rendezvous recv with no sender). Preemption
# cannot save this shape: the native call holds the slice without hitting
# the interpreter's slice cadence, so the flag is never consumed at a
# re-dispatch before the recv park. The park paths must observe the pending
# cancel at publish time and force-wake themselves; the re-dispatched slice
# then delivers CancelledError through the normal injection point (SPEC
# 13.2.3: a parked coroutine's wait is interrupted immediately by cancel).

import json
import time

function NativeThenRecv(chx) {
    # ~100ms of native CPU: the slice stays RUNNING and cannot be preempted
    # (native calls run outside the interpreter's cadence checks).
    json.parse("[" + "1,".repeat(1000000) + "1]")
    return chx.recv()
}

ch = channel(0)

t = co NativeThenRecv(ch)

# Observe the target mid-native-call so the cancel is stored while it is
# RUNNING; the recv park happens later in the SAME slice. In the
# single-worker runtime the cooperative rotation completes the target's
# first slice before the spin observes it (the target is already parked at
# recv) - canceling a parked wait is the covered delivery path there, and
# the RUNNING->park window is exercised in the parallel rounds.
spins = 0
while t.state != "running" && t.state != "waiting" && spins < 2000000 {
    spins = spins + 1
}
# One read: the target may change state between two attribute reads,
       # and a disjunction over separate reads can observe none of them.
stateNow = t.state
assert(stateNow == "running" || stateNow == "waiting",
       "target must be observed mid-native or parked, state=" + stateNow)

t.cancel()

# Bounded observation: once the recv park publishes, the cancel must
# interrupt it - the re-dispatched slice faults with
# CancelledError and t.wait re-raises it here. The native prefix call is
# uninterruptible by design (it holds the slice outside the interpreter's
# cadence), and the instrumentation multiplier is huge on detector builds
# (the json parse below runs tens of times slower under ASan), so the
# window is observed with repeated short waits under a generous overall
# deadline instead of one fixed budget. The defect this guard pins - a
# park published after the cancel never waking at all - keeps the target
# in "waiting" past any deadline, so the deadline only bounds the wait
# for healthy runs; a TimeoutError that survives it is the failure.
interrupted = false
deadline = time.timeMs() + 30000
while time.timeMs() < deadline {
    try {
        t.wait(500)
        # Completed without faulting: the cancel did not reach the park.
        assert(false, "cancel-in-window must fault the target, wait returned normally")
    } catch e {
        if type(e).name == "CancelledError" {
            interrupted = true
            break
        } else if type(e).name == "TimeoutError" {
            continue
        } else {
            assert(false, "cancel-in-window must interrupt the recv, got " + type(e).name)
        }
    }
}
assert(interrupted, "cancel during the RUNNING->park window must interrupt the parked recv (state=" +
    t.state + ")")
assert(t.state == "done", "cancelled target finished, state=" + t.state)

# The fault must be the CancelledError, delivered idempotently.
sawCancel = false
try {
    v = t.result
    assert(false, "cancelled target must fault on .result")
} catch e {
    assert(type(e).name == "CancelledError", "fault class: " + type(e).name)
    sawCancel = true
}
assert(sawCancel, "CancelledError observed")

<: "PASS test_co_cancel_park_window_race"
