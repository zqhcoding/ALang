#!al
# Guard: two real writes to the same watched path inside the same-path merge
# window must both be observable by a dependency tracker. The merge layer used
# to drop the second write permanently: the waiter times out while the disk
# already holds the new content. Also verifies a write after the window always
# delivers.
import fs
import path
import sys
import time

base = path.join(path.dirName(fs.realpath(sys.argv[0])), "watch_merge_" + str(time.timeNs()))
w = void
fs.mkDir(base)
try {
    w = fs.watch(base)
    fs.writeFile(base + "/f.txt", "A")
    r1 = fs.waitChange(w, 3000)
    assert(r1 != void, "the first write must be reported")
    time.sleep(0.05)
    fs.writeFile(base + "/f.txt", "B")
    r2 = fs.waitChange(w, 1500)
    assert(r2 != void, "a real second write inside the merge window was dropped, disk has: "
        + fs.readFile(base + "/f.txt"))
    time.sleep(0.3)
    fs.writeFile(base + "/f.txt", "C")
    r3 = fs.waitChange(w, 1500)
    assert(r3 != void, "a write after the window must deliver")
} finally {
    if w != void {
        fs.unwatch(w)
    }
    fs.removeTree(base)
}
println("PASS fs watch merge window")
