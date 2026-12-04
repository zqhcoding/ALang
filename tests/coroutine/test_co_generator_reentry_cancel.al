#!al
# Generator concurrency and cancellation family: a next() call that
# re-enters a step already in flight is refused with the Python
# "generator already executing" error (this replaced the duplicated-yield
# race), the gate releases after the step, and a cancel() on a
# yield-parked coroutine lands within one slice instead of after the
# two-second rotation valve.

import time

# ---- 1. Re-entrant next() is refused ---------------------------------------
# The deterministic re-entrancy shape on every scheduler mode: the body
# itself calls next() on its own generator through a captured handle while
# the step is executing.
selfBox = [void]
function reenter() {
    yield 1
    selfBox[0].next()
    yield 2
}
g = reenter()
selfBox[0] = g
assert(g.next() == 1, "first step yields 1")
err = 0
try {
    g.next()
} catch e : ValueError {
    err = 1
}
assert(err == 1, "re-entrant next() raises the executing error")
# The body faulted on the refused re-entrancy: the generator terminates and
# the fault replays from every later step (SPEC: exception propagation).
gone = 0
try {
    g.next()
} catch e : ValueError {
    gone = 1
}
assert(gone == 1, "the faulted generator replays its fault")

# ---- 2. The gate releases after the step -----------------------------------
function plain() {
    yield 1
    yield 2
    yield 3
}
p = plain()
seen = []
for v : p {
    seen.append(v)
}
assert(seen.len == 3 && seen[0] == 1 && seen[1] == 2 && seen[2] == 3,
    "sequential driving iterates normally, got: " + str(seen))

# ---- 3. cancel on a yield-parked coroutine lands within one slice ----------
# A held handle parks the coroutine at a bare yield; the rotation valve
# used to hold the cancel injection for up to two seconds.
w = [0]
observed = [0]
target = co function() {
    while true {
        try {
            yield
        } catch e : CancelledError {
            observed[0] = 1
            return
        }
        w[0] = w[0] + 1
    }
}
deadline = time.monotonic() + 2.0
while w[0] == 0 && time.monotonic() < deadline {
    time.sleep(0.02)
}
assert(w[0] >= 1, "the parked coroutine resumed by holding no handle")
# Park it again, then cancel: the injected cancellation must surface fast
# and OBSERVED (the body catches it and returns cleanly - an unobserved
# cancellation would be a fatal fault at exit).
t0 = time.monotonic()
assert(target.cancel() == true, "cancel on a live coroutine returns true")
deadline = time.monotonic() + 2.0
while observed[0] == 0 && time.monotonic() < deadline {
    time.sleep(0.02)
}
dt = time.monotonic() - t0
assert(observed[0] == 1, "cancel lands inside the body within the budget, took: " + str(dt))
assert(dt < 0.8, "cancel lands within a slice budget, took: " + str(dt))
print("PASS generator concurrency/cancel family")
