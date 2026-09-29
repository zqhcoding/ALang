# Pin: staggered timer wakes with many sleeping coroutines. Exercises the
# timer registration/expiry recovery path (waitable timers on Windows,
# kqueue/epoll timers on POSIX) under coroutine concurrency. Set-based
# assertions only (D7): every sleeper completes, no timing pins.
import time
import os

seen = []
sm = mutex()
function StaggeredSleeper(n) {
    extern seen
    time.sleep(0.01 * n)
    sm.lock()
    seen.append(n)
    sm.unlock()
    return n
}
hs = []
for i : range(10) {
    hs.append(co StaggeredSleeper(i + 1))
}
rs = waitAll(hs)
assert(rs.len == 10, "all sleepers joined: " + str(rs.len))
assert(seen.len == 10, "all wakeups recorded: " + str(seen.len))
total = 0
for v : seen {
    total = total + v
}
assert(total == 55, "each sleeper recorded once: " + str(total))

# the earliest and latest sleepers are identified by their value
assert(seen.contains(1), "first sleeper present")
assert(seen.contains(10), "last sleeper present")

# main coroutine sleeps while coros sleep: the event loop pumps both
gate = atomic(0)
function GateSpin(g) {
    n = 0
    while g.get() == 0 {
        yield
        n = n + 1
    }
    return n
}
gs = co GateSpin(gate)
time.sleep(0.05)
gate.set(1)
assert(gs.result > 0, "coro progressed during main sleep")

<: "PASS win coro timers"
