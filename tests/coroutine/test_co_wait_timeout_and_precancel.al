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
ran = {"never": 0}
function NeverRuns() {
    extern ran
    ran["never"] = 1
    return 1
}
n = co NeverRuns()
assert(n.cancel() == true, "cancel of ready coroutine")
try {
    x = n.result
    assert(false, "result must rethrow the cancel")
} catch e {
    # CancelledError delivered at the coroutine's first slice.
}
assert(n.done == true, "cancelled-before-start done")
assert(ran["never"] == 0, "body must not run after pre-start cancel")

<: "PASS wait timeout form + pre-start cancel"
