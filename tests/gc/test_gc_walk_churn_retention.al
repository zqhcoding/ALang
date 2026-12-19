#!al
# Guard: walking a directory tree in a loop must not ramp the live set. The
# walk/scanDir produce paths retained the per-iteration references and only
# drained when unrelated allocation pressure pushed a collection; explicit
# collect calls did not reclaim them, so long-running pollers grew without
# bound.
import fs
import gc
import path
import sys
import time

root = path.join(path.dirName(fs.realpath(sys.argv[0])), "walk_retain_" + str(time.timeNs()))
fs.mkDir(root + "/a/b/c", true)
fs.writeFile(root + "/a/b/c/f.txt", "x")
fs.mkDir(root + "/a/b/c/d", true)
fs.writeFile(root + "/a/b/c/d/g.txt", "y")

function Rounds(n) {
    i = 0
    while i < n {
        for e : fs.walk(root) {
            _ = e
        }
        i += 1
    }
}
try {
    Rounds(10)
    before = gc.stats()["live"]
    gc.collect("full")
    Rounds(400)
    gc.collect("full")
    after = gc.stats()["live"]
    growth = after - before
    println("walk churn live growth over 400 rounds: " + str(growth))
    assert(growth < 400, "walk churn ramps the live set: growth=" + str(growth))
} finally {
    fs.removeTree(root)
}
println("PASS walk churn retention")
