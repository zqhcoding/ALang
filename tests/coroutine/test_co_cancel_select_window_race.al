# Regression (cancel park window, select form): a cancel landing while the
# target was RUNNING inside a native call was lost when the same slice then
# parked in channelSelect - no park path re-checked cancelRequested, so the
# poll loop ran to its own deadline (or forever for a deadline-less select)
# even though a cancel was pending. The park must observe the pending
# cancel at WAITING-publish time and force-wake itself; the re-dispatched
# slice start disposes the select poll state and delivers CancelledError
#

import json
import time

chA = channel(0)
chB = channel(0)

function NativeThenSelect() {
    # ~100ms of native CPU: the slice stays RUNNING and cannot be preempted.
    json.parse("[" + "1,".repeat(1000000) + "1]")
    return channelSelect([[chA, "recv"], [chB, "recv"]], 5000)
}


t = co NativeThenSelect()

# Observe the target mid-native-call so the cancel is stored while RUNNING;
# the select park happens later in the SAME slice. In the single-worker
# runtime the rotation may complete the first slice before the spin
# observes it (the target is already parked) - canceling a parked select is
# the covered delivery path there.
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
    r = t.wait(2000)
    assert(false, "cancelled target must not complete the select, got " + str(r))
} catch e {
    if type(e).name == "CancelledError" {
        sawCancel = true
    } else {
        assert(false, "cancel-in-window must interrupt the select, got " + type(e).name)
    }
}
elapsedMs = time.timeMs() - startMs
assert(sawCancel, "CancelledError observed")
assert(elapsedMs < 2500, "cancel must interrupt the parked select promptly (took " + str(elapsedMs) + "ms)")

# The channels stay usable after the interrupted select.
done = channel(1)
done.send(7)
r2 = channelSelect([[done, "recv"]], 1000)
assert(r2[0] == 0 && r2[1] == 7, "channel usable after the interrupted select: " + str(r2))

<: "PASS test_co_cancel_select_window_race"
