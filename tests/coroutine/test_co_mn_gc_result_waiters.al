# Regression (parallel runtime): a coroutine parked in RunCoroUntilDone
# waiting on another coroutine's result (MnParkForResult) was referenced
# ONLY by the target's resultWaiters vector, which the GC never traced.
# The mark phase swept the parked waiter regardless of its refcount (the
# sweep frees unmarked non-string objects unconditionally), so under
# allocation pressure a fire-and-forget observer was freed mid-wait and the
# target's completion then woked a freed frame (UAF). Observers must be
# GC-reachable through their target while parked. The forced low GC
# threshold makes every parked observer cross at least one collection.

import time

function Target(n) {
    sink = []
    i = 0
    while i < 2000 {
        sink.append({"i": n * 100000 + i})
        i = i + 1
    }
    time.sleep(0.05)
    return n
}

function Observe(t) {
    return t.result
}

round = 0
while round < 30 {
    t = co Target(round)
    # Fire-and-forget observer: no handle keeps its frame alive; only the
    # (untraced, pre-fix) resultWaiters entry references it while parked.
    co Observe(t)
    round = round + 1
}

# Drain: every target and observer must complete cleanly.
time.sleep(1.0)

# Post-drain liveness: a fresh observed pair must still work.
final = co Target(999)
fo = co Observe(final)
assert(fo.result == 999, "observed pair healthy after the churn: " + str(fo.result))

<: "PASS test_co_mn_gc_result_waiters"
