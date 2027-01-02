#!al
# Guard: an anonymous function bound through a multiple-assignment target
# must not leak when its body reads the holder name. The single-target form
# is reclaimed without per-creation retention; the multiple-target form
# skipped the holder registration and retained about 130 bytes per creation.
# The guard churns until the resident footprint settles, then stops: a leak
# keeps the footprint growing in every churn (about 5 MB per churn here) and
# the settling loop runs out of rounds. Settled means a round-to-round
# growth of at most 512 KB once the warm-up rounds are over; an exact
# repeat is not required, because a collector's own bookkeeping can move
# the footprint by a few tens of KB between rounds without a leak.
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
previous = RssKb()
for round : range(8) {
    Churn()
    current = RssKb()
    if round >= 3 && current - previous <= 512 {
        settled = true
        break
    }
    previous = current
}
assert(settled, "multi-target anonymous self-reference rings retain process memory: the footprint keeps growing (" +
                str(previous) + " KB)")
println("PASS multi-target anonymous capture ring leak-free")
