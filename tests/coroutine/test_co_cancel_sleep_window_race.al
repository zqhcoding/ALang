# Regression (cancel park window, sleep form): a cancel landing while the
# target is RUNNING inside a native call was lost when the same slice then
# parked in time.sleep - no park path re-checked cancelRequested, so the
# flag slept until the sleep expired (the next slice start only consumed it
# afterwards). The park must observe the pending cancel at WAITING-publish
# time and force-wake itself (the parked wait is interrupted
# immediately).
#
# Red behavior: the observer's bounded wait(2000) expires while the target
# is still inside the 3s sleep; the cancel is delivered only after the
# sleep completes.

import json
import time

function NativeThenSleep(secs) {
    # ~100ms of native CPU (json parse over a large literal array): the slice
    # stays RUNNING and cannot be preempted.
    json.parse("[" + "1,".repeat(1000000) + "1]")
    time.sleep(secs)
    return "slept"
}


t = co NativeThenSleep(3.0)

# Observe the target mid-native-call so the cancel is stored while RUNNING;
# the sleep park happens later in the SAME slice. In the single-worker
# runtime the cooperative rotation completes the target's first slice before
# the spin observes it (the target is already parked in the sleep) -
# canceling a parked wait is the covered delivery path there, and the
# RUNNING->park window is exercised in the parallel rounds.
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

startMs = time.timeMs()
sawCancel = false
try {
    v = t.wait(2000)
    assert(false, "cancelled target must not complete normally, got " + str(v))
} catch e {
    if type(e).name == "CancelledError" {
        sawCancel = true
    } else {
        assert(false, "cancel-in-window must interrupt the sleep, got " + type(e).name)
    }
}
elapsedMs = time.timeMs() - startMs
assert(sawCancel, "CancelledError observed")
assert(elapsedMs < 2500, "cancel must interrupt the parked sleep promptly (took " + str(elapsedMs) + "ms)")
assert(t.state == "done", "cancelled target finished, state=" + t.state)

<: "PASS test_co_cancel_sleep_window_race"
