# Regression (parallel runtime): waitAny executed inside a worker coroutine
# ran the legacy main-thread pump body unconditionally - it iterated the
# coordinator-only readyQueue_ (a data race with the main pump), skipped the
# parkTeardown exclusion in its dispatch test, and busy-spun instead of
# parking. Worker-context waitAny must route through the same worker/main
# split as RunCoroUntilDone. This guard pins the functional contract from
# inside coroutines: first-completed index, deadline form, mixed
# sleep/compute targets, and completion of every target.

import time

function Sleepy(ms, tag) {
    time.sleep(ms)
    return tag
}

function Compute(spins, tag) {
    i = 0
    while i < spins {
        i = i + 1
    }
    return tag
}

function WaitAnyWorker3(a, b, c) {
    idx = waitAny([a, b, c], 5000)
    return idx
}

function WaitAnyWorker2(a, b) {
    idx = waitAny([a, b], 5000)
    return idx
}

# Case 1: sleep targets with staggered deadlines - the earliest sleeper wins.
a = co Sleepy(0.15, "a")
b = co Sleepy(0.30, "b")
c = co Compute(2000000, "c")
w1 = co WaitAnyWorker3(a, b, c)
idx1 = w1.result
assert(idx1 == 0 || idx1 == 2, "first-completed index from a worker (got " + str(idx1) + ")")
assert(a.wait(5000) == "a", "sleep target a completed")
assert(b.wait(5000) == "b", "sleep target b completed")
assert(c.wait(5000) == "c", "compute target c completed")

# Case 2: compute-first ordering.
d = co Compute(4000000, "d")
e = co Sleepy(0.25, "e")
w2 = co WaitAnyWorker2(d, e)
idx2 = w2.result
assert(idx2 == 0, "compute target wins before the sleeper (got " + str(idx2) + ")")
assert(d.wait(5000) == "d", "compute target d completed")
assert(e.wait(5000) == "e", "sleep target e completed")

# Case 3: timeout form from a worker - unfinishable targets, bounded wait.
f = co Sleepy(5.0, "f")
w3 = co function(tf) {
    try {
        waitAny([tf], 300)
        return "no-timeout"
    } catch err {
        return type(err).name
    }
}(f)
r3 = w3.result
assert(r3 == "TimeoutError", "worker waitAny timeout form (got " + str(r3) + ")")
assert(f.state != "done", "timed-out target keeps running (SPEC 13.2.4)")
f.cancel()
try {
    f.result
} catch err {
    assert(type(err).name == "CancelledError", "cancel class: " + type(err).name)
}

<: "PASS test_co_waitany_worker_parallel"
