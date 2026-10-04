# Regression (cancel park window, select form): a cancel landing while the
# target was RUNNING inside a native call was lost when the same slice then
# parked in channelSelect - no park path re-checked cancelRequested, so the
# poll loop ran to its own deadline (or forever for a deadline-less select)
# even though a cancel was pending. The park must observe the pending
# cancel at WAITING-publish time and force-wake itself; the re-dispatched
# slice start disposes the select poll state and delivers CancelledError
# (SPEC 13.2.3).

import re
import time

chA = channel(0)
chB = channel(0)

function NativeThenSelect(payload) {
    # ~100ms of native CPU: the slice stays RUNNING and cannot be preempted.
    re.match("(a+)+$", payload)
    return channelSelect([[chA, "recv"], [chB, "recv"]], 5000)
}

payload = "a".repeat(26) + "!"

t = co NativeThenSelect(payload)

# Observe the target mid-native-call so the cancel is stored while RUNNING;
# the select park happens later in the SAME slice. In the single-worker
# runtime the rotation may complete the first slice before the spin
# observes it (the target is already parked) - canceling a parked select is
# the covered delivery path there.
spins = 0
while t.state != "running" && t.state != "waiting" && spins < 2000000 {
    spins = spins + 1
}
assert(t.state == "running" || t.state == "waiting",
       "target must be observed mid-native or parked, state=" + t.state)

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
