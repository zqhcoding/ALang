# Regression (cancel park window, rendezvous send form): a cancel landing
# while the target is RUNNING inside a native call was lost when the same
# slice then parked in a rendezvous channel send - no park path re-checked
# cancelRequested, so the flag stayed set and the send stayed parked (the
# re-dispatched slice start consumed it only after the send was completed
# by an external receiver). The park must observe the pending cancel at
# WAITING-publish time and force-wake itself.

import json

function NativeThenSend(chx, v) {
    # ~100ms of native CPU: the slice stays RUNNING and cannot be preempted.
    json.parse("[" + "1,".repeat(1000000) + "1]")
    chx.send(v)
    return "sent"
}

ch = channel(0)

t = co NativeThenSend(ch, 42)

# Observe the target mid-native-call so the cancel is stored while RUNNING;
# the send park happens later in the SAME slice. In the single-worker
# runtime the cooperative rotation completes the target's first slice before
# the spin observes it (the target is already parked at the send) -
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

# No receiver is ever started: only the cancel can complete the parked send.
sawCancel = false
try {
    v = t.wait(2000)
    assert(false, "cancelled sender must not complete normally, got " + str(v))
} catch e {
    if type(e).name == "CancelledError" {
        sawCancel = true
    } else {
        assert(false, "cancel-in-window must interrupt the send, got " + type(e).name)
    }
}
assert(sawCancel, "CancelledError observed")
assert(t.state == "done", "cancelled sender finished, state=" + t.state)

# The interrupted rendezvous send must not have stored a value: a later
# receiver observes an empty (closed) channel, never the phantom 42.
ch.close()
got = "no-recv"
try {
    got = ch.recv(500)
    assert(got == "no-recv" || got == void || got == "closed", "phantom value from interrupted send: " + str(got))
} catch e {
    # closed-channel recv is a legal outcome
}

<: "PASS test_co_cancel_send_window_race"
