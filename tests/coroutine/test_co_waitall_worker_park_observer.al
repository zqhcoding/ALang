# Regression (single-worker runtime): waitAll executed inside a worker
# coroutine ran a blocking pump inside its own slice - the frame stayed
# RUNNING, so another coroutine observing it with .wait hit the
# single-worker RUNNING-frame wait-cycle refusal (a false positive: the
# waitAll-er is making progress, not deadlocked) and the observer's fault
# then terminated the process through the unobserved accounting. A
# sub-coroutine waitAll must park as a result observer of its targets,
# exactly like the worker waitAny, in BOTH runtimes.

import time

function Sleepy(ms, tag) {
    time.sleep(ms)
    return tag
}

function WaitAllWorker(a, b) {
    r = waitAll([a, b], 5000)
    return str(r[0]) + str(r[1])
}

# Case 1: another coroutine observes the waitAll-er while it waits.
a = co Sleepy(0.15, "a")
b = co Sleepy(0.30, "b")
w = co WaitAllWorker(a, b)
obs = co function(ww) {
    r = ww.wait(5000)
    return "obs:" + str(r)
}(w)
time.sleep(0.60)
assert(w.state == "done", "waitAll worker done (got " + w.state + ")")
assert(w.result == "ab", "waitAll result (got " + str(w.result) + ")")
assert(obs.state == "done", "observer done (got " + obs.state + ")")
assert(obs.result == "obs:ab", "observer saw the result (got " + str(obs.result) + ")")

# Case 2: undriven waitAll - main never observes the waiter; target
# completion must wake the parked waiter through the DONE bookkeeping.
c = co Sleepy(0.15, "c")
d = co Sleepy(0.30, "d")
w2 = co WaitAllWorker(c, d)
time.sleep(0.60)
assert(c.state == "done" && d.state == "done", "targets completed")
assert(w2.state == "done", "undriven waitAll worker finished (got " + w2.state + ")")
assert(w2.result == "cd", "undriven waitAll result (got " + str(w2.result) + ")")

# Case 3: fault of a waitAll target rethrows at the waiter's observation.
function Faulty() {
    throw ValueError("boom")
}
function FaultWaitAll(t, g) {
    r = waitAll([t, g], 5000)
    return "no-fault"
}
t = co Faulty()
g = co Sleepy(0.10, "g")
fw = co FaultWaitAll(t, g)
time.sleep(0.40)
assert(fw.state == "done", "fault-waiting worker finished (got " + fw.state + ")")
try {
    r = fw.result
    assert(false, "faulted waitAll worker must rethrow at .result")
} catch e {
    assert(type(e).name == "ValueError", "fault class through waitAll (got " + type(e).name + ")")
}

<: "PASS test_co_waitall_worker_park_observer"
