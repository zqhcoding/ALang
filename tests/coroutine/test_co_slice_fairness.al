#!al
# Wall-clock slice fairness (sysmon scheduling model): production coroutine
# slices carry no instruction cap - they end on the 2ms wall-clock budget
# (kCoroSliceTimeBudgetMs) or a sysmon targeted preemption, never on an
# instruction count. Two compute-bound coroutines must therefore interleave
# instead of one starving the other, and a compute spinner must not delay an
# I/O-sleeping coroutine's wakeup beyond the slice budget.

import time

mk = function(m) {
    return function() {
        acc = 0
        for i : range(300000) {
            acc = acc + i % m
        }
        return acc
    }
}

# 1) Two equal compute loops: neither may starve the other.
c1 = co mk(7)()
c2 = co mk(5)()
t0 = time.timeMs()
r2 = c2.result
t1 = time.timeMs()
r1 = c1.result
t2 = time.timeMs()
assert(r1 > 0 && r2 > 0, "compute coros returned values")
# If c1 only started after c2 fully finished, t2-t1 would be c1's entire
# runtime (~equal to t1-t0). Interleaved slices leave c1 nearly done by the
# time c2 lands, so the tail gap stays tiny.
gap = t2 - t1
assert(gap < 2000, "coro 1 starved behind coro 2: gap=" + str(gap) + "ms")

# 2) A compute spinner must not block a sleeping coroutine's wakeup: the
#    spinner yields at its slice budget, so the event loop keeps pumping and
#    the sleeper resumes at its sleep duration (+ scheduling slack).
spinner = co mk(7)()
sleeper = co {
    time.sleep(0.05)
    return 1
}
t3 = time.timeMs()
s = sleeper.result
t4 = time.timeMs()
spinWait = t4 - t3
assert(s == 1, "sleeper returned its value")
assert(spinWait < 1000, "sleep coro starved by spinner: " + str(spinWait) + "ms")
r3 = spinner.result
assert(r3 > 0, "spinner completed with a value")

<: "PASS: fairness gap=" + str(gap) + "ms sleep-resume=" + str(spinWait) + "ms total=" + str(t4 - t0) + "ms"
