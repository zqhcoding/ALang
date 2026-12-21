#!al
# Guard: a cancel() on a body that never parks and never yields is still
# delivered. A frame that is not inside a try region when its cancel is
# noticed defers the delivery by one slice, so a body that catches around
# its yields gets the CancelledError at its next yield. A body with no try
# at all used to re-arm that deferral at every slice start, so the cancel
# was never injected: the coroutine ran forever, a waiter timed out and the
# exit drain never finished. The waiter measures the bound here - the wait
# returns through CancelledError well inside its timeout, in every
# scheduling form.
import time

function WaitCancelled(c, tag) {
    fault = "none"
    t0 = time.monotonic()
    try {
        c.wait(10000)
    } catch e : CancelledError {
        fault = "CancelledError"
    } catch e {
        fault = type(e).name
    }
    took = time.monotonic() - t0
    assert(fault == "CancelledError", tag + ": the busy body must receive its cancel, the waiter saw " + fault)
    assert(took < 5.0, tag + ": the cancel is delivered within a few slices, took " + str(took))
    assert(c.state == "done", tag + ": the cancelled body finished, state=" + c.state)
}

# Shape 1: cancelled before its first dispatch, no try in the body.
a = co (function() { while true { } })()
assert(a.cancel(), "cancel on a fresh coroutine returns true")
WaitCancelled(a, "cancel before first dispatch")

# Shape 2: cancelled while it is already spinning.
b = co (function() { while true { } })()
time.sleep(0.02)
assert(b.cancel(), "cancel on a running coroutine returns true")
WaitCancelled(b, "cancel while running")

# Shape 3: the body computes for a while, then would yield: the cancel must
# not wait for that yield.
n = [0]
c = co (function() {
    while true {
        i = 0
        while i < 20000000 {
            i = i + 1
        }
        yield
    }
})()
time.sleep(0.02)
assert(c.cancel(), "cancel on a computing coroutine returns true")
WaitCancelled(c, "cancel while computing")

<: "PASS busy body cancel"
