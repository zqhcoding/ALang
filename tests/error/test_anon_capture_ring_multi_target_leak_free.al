#!al
# Guard: an anonymous function bound through a multiple-assignment target
# must not leak when its body reads the holder name. The single-target form
# is reclaimed without per-creation retention; the multiple-target form
# skipped the holder registration and retained about 130 bytes per creation.
# The guard churns until the resident footprint repeats, then measures one
# more churn: a leak keeps the footprint growing in every churn and the
# settling loop runs out of rounds.
import gc
import os
import sys

function MakeSelfRef() {
    a, b = [function() { return a }, 1]
    return a
}

function Churn() {
    i = 0
    while i < 40000 {
        g = MakeSelfRef()
        i += 1
    }
    gc.collect("full")
}

function RssKb() {
    return sys.processMemory(os.pid()).rssKb
}

settled = false
previous = -1
for round : range(8) {
    Churn()
    current = RssKb()
    if current == previous {
        settled = true
        break
    }
    previous = current
}
assert(settled, "multi-target anonymous self-reference rings retain process memory: the footprint never repeats (" +
                str(previous) + " KB)")
println("PASS multi-target anonymous capture ring leak-free")
