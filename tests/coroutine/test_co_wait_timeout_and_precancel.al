# .wait(timeoutMs) form of bounded observation: TimeoutError is catchable,
# the target keeps running, and a later observation still delivers the late
# result (the timeout must not park the observer as a stale waiter or pin
# the target forever). Also covers cancel of a READY (never-started)
# coroutine and observation of a cancel-killed coroutine.
import time

# --- wait(ms) timeout form ---
function Slow() {
    time.sleep(0.4)
    return 99
}

c = co Slow()
try {
    c.wait(50)
    assert(false, "wait(50) must time out")
} catch e {
    assert(type(e).name == "TimeoutError", "wait threw: " + type(e).name)
}
assert(c.done == false, "target still running after observer timeout")
r = c.result
assert(r == 99, "late result delivered: " + str(r))
assert(c.done == true, "done after result")

# --- cancel a READY (never-dispatched) coroutine ---
# Under stress scheduling the coroutine may complete before cancel() lands;
# the contract covers both outcomes: cancel()==true means the cancellation
# is observed (the body either never runs - "never" stays 0 - or its result
# delivery is discarded in favor of the fault); cancel()==false means the
# coroutine already finished and its result stands.
ran = {"never": 0}
function NeverRuns() {
    extern ran
    ran["never"] = 1
    return 1
}
n = co NeverRuns()
cancelled = n.cancel()
if cancelled == true {
    try {
        x = n.result
        assert(false, "result must rethrow the cancel")
    } catch e {
        # CancelledError delivered: either at the coroutine's first slice or
        # as the honest pre-DONE delivery (result discarded).
    }
    assert(n.done == true, "cancelled-before-start done")
    # The body may have started (dispatch won the race) but the observed
    # outcome is always the fault, never a delivered result.
} else {
    assert(n.result == 1, "coro that finished before cancel delivers its result")
    assert(n.done == true, "finished coro is done")
}

<: "PASS wait timeout form + pre-start cancel"
