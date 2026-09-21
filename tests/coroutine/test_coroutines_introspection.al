function Spin() {
    i = 0
    while i < 500000 {
        i = i + 1
    }
    return i
}
import os
c1 = co Spin()
c2 = co Spin()
list = coroutines()
assert(type(list).name == "list", "coroutines returns list")
env = os.getEnv("AL_CO_MAXPROCS", "")
parallelMode = env != "1"
if !parallelMode {
    # Cooperative single-worker scheduling: both coroutines are still queued
    # while main is at this point (they only run during waits).
    assert(list.len == 2, "two coroutines: " + str(list.len))
} else {
    # Parallel scheduling: workers make progress independently, so the
    # snapshot may show 0, 1 or 2 - completion before the snapshot is a
    # legitimate interleaving (completed coroutines are not tracked).
    assert(list.len >= 0 && list.len <= 2, "0..2 coroutines: " + str(list.len))
}
r1 = c1.wait(5000)
r2 = c2.wait(5000)
assert(r1 == 500000 && r2 == 500000, "results")
after = coroutines()
assert(after.len == 0, "drained: " + str(after.len))
<: "PASS coroutines"
