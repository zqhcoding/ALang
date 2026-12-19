#!al
# Guard: anonymous function definitions must not leak. A local holding an
# anonymous function that reads the same local forms a closure ring; the
# named forms are rejected by the compiler, so the anonymous forms must be
# reclaimed without per-creation retention. The defect retained about 130
# bytes of process memory per churned self-referencing closure even though
# the GC live count returned to baseline. The guard measures the resident
# footprint of a closure-only churn, which isolates the retention signal.
import gc
import os
import sys

function MakeSelfRef() {
    f = function() {
        return f
    }
    return f
}
m0 = sys.processMemory(os.pid()).rssKb
i = 0
while i < 40000 {
    g = MakeSelfRef()
    i += 1
}
gc.collect("full")
m1 = sys.processMemory(os.pid()).rssKb
delta = m1 - m0
println("anon self-ref churn rss delta KB: " + str(delta))
assert(delta < 4000, "anonymous self-reference rings retain process memory: " + str(delta) + " KB per 40000 closures")
println("PASS anon capture ring leak-free")
