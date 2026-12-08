#!al
# Guard: `co` on a SOURCE-module function (the module-namespace spawn form -
# the receiver travels through the spawn protocol as a module binding). No
# test spawned a source-module function through this form before; the pin
# risk named by the quota-family ticket was the receiver slot leaking per
# spawn. The module namespace itself is rooted by the import cache by
# design, so collectibility is not assertable via weakref here (the
# instance-receiver form's collectibility is pinned by
# test_co_quota_family.al). This guard pins results, concurrency and a
# volume loop over the form.
import co_spawn_helper as H

# ---- 1. Results are correct across the spawn loop -------------------------
i = 0
while i < 40 {
    h = co H.Bump(i)
    try {
        assert(h.wait(10000) == i + 1, %"spawn " + str(i) + " returned the wrong value")
    } catch e : TimeoutError {
        assert(false, "source-module spawn " + str(i) + " did not complete")
    }
    i = i + 1
}
assert(H.spawnCount[0] == 40, %"every spawn must have run, got: {H.spawnCount[0]}")

# ---- 2. Concurrent source-module spawns -----------------------------------
handles = []
i = 0
while i < 4 {
    handles.append(co H.Bump(100 + i))
    i = i + 1
}
i = 0
while i < 4 {
    try {
        v = handles[i].wait(10000)
        assert(v == 100 + i + 1, %"concurrent spawn " + str(i) + " returned " + str(v))
    } catch e : TimeoutError {
        assert(false, "concurrent spawn " + str(i) + " did not complete")
    }
    i = i + 1
}
assert(H.spawnCount[0] == 44, %"the concurrent spawns must also have run, got: {H.spawnCount[0]}")

# ---- 3. Volume loop: the form stays healthy under repeated spawns ---------
i = 0
while i < 200 {
    h = co H.Bump(i)
    try {
        h.wait(10000)
    } catch e : TimeoutError {
        assert(false, "volume spawn " + str(i) + " did not complete")
    }
    i = i + 1
}
assert(H.spawnCount[0] == 244, %"the volume loop must have run every spawn, got: {H.spawnCount[0]}")

<: "PASS: co on a source-module function spawns, runs concurrently and sustains volume"
