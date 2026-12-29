#!al
# Guard: anonymous function definitions must not leak. A local holding an
# anonymous function that reads the same local forms a closure ring; the
# named forms are rejected by the compiler, so the anonymous forms must be
# reclaimed without per-creation retention. The defect retained about 130
# bytes of process memory per churned self-referencing closure even though
# the GC live count returned to baseline. The guard measures the resident
# footprint of a closure-only churn, which isolates the retention signal.
# The resident footprint of a run settles over its first churns (heap
# growth rounded to whole huge pages on kernels that back anonymous memory
# with them), so the guard first churns until the footprint repeats, then
# measures one more churn: a leak keeps the footprint growing in every
# churn and the settling loop runs out of rounds.
import gc
import os
import sys

function MakeSelfRef() {
    f = function() {
        return f
    }
    return f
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
assert(settled, "anonymous self-reference rings retain process memory: the footprint never repeats (" +
                str(previous) + " KB)")
m0 = RssKb()
Churn()
m1 = RssKb()
delta = m1 - m0
println("anon self-ref churn rss delta KB: " + str(delta))
assert(delta < 4000, "anonymous self-reference rings retain process memory: " + str(delta) + " KB per 40000 closures")
println("PASS anon capture ring leak-free")
