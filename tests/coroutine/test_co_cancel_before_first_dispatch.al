#!al
# Guard: a cancel() landing before the coroutine's first dispatch is
# delivered where the body's catch can see it (SPEC 13.2.3).
#
# The injection used to fire at instruction zero of the first slice, before
# the body installed its try frames, so the handler search saw no catch and
# the cancellation faulted a body that clearly catches (deterministic in the
# two-phase shape). The first slice now defers the injection until the
# first handler is live; a body without try delivers through the park
# re-check or the post-slice result discard instead.
import time

function Sleeper(tag) {
    try {
        time.sleep(10)
        return "finished"
    } catch e {
        return "caught" + tag
    }
}

# Shape 1: cancel after the body started (regression face).
a = co Sleeper("A")
time.sleep(0.05)
assert(a.cancel(), "cancel on a started coroutine returns true")
r1 = a.wait(5000)
assert(r1 == "caughtA", %"started-cancel must be caught, got {r1}")

# Shape 2: create-then-cancel (never dispatched before the cancel).
b = co Sleeper("B")
assert(b.cancel(), "cancel before first dispatch returns true")
r2 = b.wait(5000)
assert(r2 == "caughtB", %"create-cancel must route through the body catch, got {r2}")

# Shape 3: no try in the body - the cancel faults (no catch can exist) and
# the waiter observes a catchable CancelledError.
function NoTry() {
    time.sleep(10)
    return "done"
}
c = co NoTry()
assert(c.cancel(), "cancel before first dispatch returns true (no-try body)")
faultSeen = false
try {
    c.wait(5000)
} catch e : CancelledError {
    faultSeen = true
}
assert(faultSeen, "no-try body delivers CancelledError to the waiter")

# Shape 4: an uncancelled coroutine is unaffected by the defer window.
function Quick() {
    time.sleep(0.02)
    return "clean"
}
d = co Quick()
assert(d.wait(5000) == "clean", "uncancelled coroutine completes normally")

<: "test_co_cancel_before_first_dispatch: PASS"
