#!al
# Multiple concurrent file watches: any number of watches may be active at
# the same time, each carrying its own id. fs.watch accepts a list of paths
# (one id covering every root, nested roots deduplicated, one missing path
# leaves no watch registered) and fs.waitChange accepts a list of ids
# (returns the change path from whichever watch fires first). Events of one
# watch never wake a waiter parked on another; unwatching one id of a
# multi-id wait wakes the waiter with void and leaves the other watches
# working.

import fs
import os
import time

failCount = {"n": 0}
function Check(name, cond) {
    if !cond {
        failCount["n"] = failCount["n"] + 1
        print("FAIL: " + name)
    }
}

# On Windows the delivered event path carries the drive prefix (the backend
# canonicalizes the root with GetFullPathName), so the base must be absolute
# in the same spelling the events use; /tmp/... would strip it.
isWin = os.uname()["sysname"] == "Windows"
stamp = str(time.timeNs())
base = isWin ? str(os.getEnv("TEMP")) + "\\al_fs_watch_multi_" + stamp : "/tmp/al_fs_watch_multi_" + stamp
dirA = base + "_a"
dirB = base + "_b"
dirC = base + "_c"
fs.mkDir(dirA)
fs.mkDir(dirB)
fs.mkDir(dirC)
try {
    # ---- two independent watches, events stay with their own watch
    wA = fs.watch(dirA)
    wB = fs.watch(dirB)
    hA = co (function() { return fs.waitChange(wA, 3000) })()
    hB = co (function() { return fs.waitChange(wB, 3000) })()
    time.sleep(0.15)
    fs.writeFile(dirB + "/b.txt", "b")
    rB = hB.wait(3000)
    Check("the B watch sees the B change", rB != void && str(rB).startsWith(dirB))
    fs.writeFile(dirA + "/a.txt", "a")
    rA = hA.wait(3000)
    Check("the A watch sees the A change", rA != void && str(rA).startsWith(dirA))
    fs.unwatch(wA)
    fs.unwatch(wB)

    # ---- fs.watch accepts a list of paths: one id covers every root
    wAB = fs.watch([dirA, dirB])
    r = fs.waitChange(wAB, 1500)
    Check("an idle list watch times out with void", r == void)
    h = co (function() { return fs.waitChange(wAB, 3000) })()
    time.sleep(0.15)
    fs.writeFile(dirB + "/b2.txt", "b2")
    r = h.wait(3000)
    Check("a list watch reports the changed root", r != void && str(r).startsWith(dirB))
    fs.unwatch(wAB)

    # ---- nested roots dedup: watching [dirC, dirC] registers once
    wDup = fs.watch([dirC, dirC])
    Check("duplicate roots keep one watch id", wDup != void)
    fs.writeFile(dirC + "/c.txt", "c")
    r = fs.waitChange(wDup, 2000)
    Check("the deduplicated watch still reports changes", r != void && str(r).startsWith(dirC))
    fs.unwatch(wDup)

    # ---- one missing path leaves no watch registered
    errored = false
    try {
        fs.watch([dirA, base + "_missing"])
    } catch e {
        errored = true
    }
    Check("a missing path rejects the whole watch call", errored)

    # ---- fs.waitChange accepts a list of ids; the first fire wins
    wA2 = fs.watch(dirA)
    wB2 = fs.watch(dirB)
    h = co (function() { return fs.waitChange([wA2, wB2], 3000) })()
    time.sleep(0.15)
    fs.writeFile(dirA + "/a2.txt", "a2")
    r = h.wait(3000)
    Check("a multi-id wait returns the firing watch's path", r != void && str(r).startsWith(dirA))
    # the other watch keeps working
    h = co (function() { return fs.waitChange(wB2, 3000) })()
    time.sleep(0.15)
    fs.writeFile(dirB + "/b3.txt", "b3")
    r = h.wait(3000)
    Check("a watch not involved in the multi-id wait keeps working", r != void && str(r).startsWith(dirB))
    fs.unwatch(wA2)
    fs.unwatch(wB2)

    # ---- unwatching one id of a parked multi-id wait wakes it with void
    wA3 = fs.watch(dirA)
    wB3 = fs.watch(dirB)
    h = co (function() { return fs.waitChange([wA3, wB3], 3000) })()
    time.sleep(0.15)
    ok = fs.unwatch(wA3)
    Check("unwatch returns true for the live id", ok == true)
    r = h.wait(3000)
    Check("unwatching one id wakes the multi-id wait with void", r == void)
    # the surviving watch still delivers
    h = co (function() { return fs.waitChange(wB3, 3000) })()
    time.sleep(0.15)
    fs.writeFile(dirB + "/b4.txt", "b4")
    r = h.wait(3000)
    Check("the surviving watch delivers after the other was unwatched", r != void && str(r).startsWith(dirB))
    fs.unwatch(wB3)

    # ---- unknown ids in a list are rejected
    errored = false
    try {
        fs.waitChange([wB3, 999999], 100)
    } catch e {
        errored = true
    }
    Check("an unknown id in the list is rejected", errored)

    # ---- a second watch on the same tree registers alongside the first
    w1 = fs.watch(dirA)
    w2 = fs.watch(dirA)
    Check("two watches on the same tree carry distinct ids", w1 != w2)
    h = co (function() { return fs.waitChange(w2, 2000) })()
    time.sleep(0.15)
    fs.writeFile(dirA + "/a3.txt", "a3")
    r2 = h.wait(2000)
    Check("the second watch of the same tree delivers", r2 != void && str(r2).startsWith(dirA))
    fs.unwatch(w1)
    fs.unwatch(w2)
} finally {
    fs.removeTree(dirA)
    fs.removeTree(dirB)
    fs.removeTree(dirC)
}

if failCount["n"] == 0 {
    print("PASS fs watch multi")
} else {
    print("fs watch multi: " + str(failCount["n"]) + " failures")
    assert(false)
}
