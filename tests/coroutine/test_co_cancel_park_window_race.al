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

import re

function NativeThenRecv(chx, payload) {
    # ~100ms of native CPU: the slice stays RUNNING and cannot be preempted
    # (native calls run outside the interpreter's cadence checks).
    re.match("(a+)+$", payload)
    return chx.recv()
}

ch = channel(0)
payload = "a".repeat(26) + "!"

t = co NativeThenRecv(ch, payload)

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
assert(t.state == "running" || t.state == "waiting",
       "target must be observed mid-native or parked, state=" + t.state)

t.cancel()

# Bounded observation: the parked recv must be interrupted promptly. A
# TimeoutError here means the cancel was lost in the RUNNING->park window.
interrupted = false
try {
    t.wait(2000)
    interrupted = true
} catch e {
    if type(e).name == "CancelledError" {
        interrupted = true
    } else {
        assert(false, "cancel-in-window must interrupt the recv, got " + type(e).name)
    }
}
assert(interrupted, "cancel during the RUNNING->park window must interrupt the parked recv")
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
