#!al
# Guard: an explicit cycle collection reclaims an unreachable object island
# in every process GC mode. SPEC 17.2.3 states gc.collect("cycle") converges
# and reclaims an island in every mode. Under AL_GC_MODE=cycle the explicit
# round reports state completed with freed 0 and the island survives any
# number of repeated explicit collects, while rc and full free it at once.
import gc

class Node { next = void }

function MakeIsland() {
    x = Node()
    y = Node()
    x.next = y
    y.next = x
    x = 0
    y = 0
    return 0
}

MakeIsland()
j = 0
while gc.liveCount("Node") != 0 && j < 100 {
    gc.collect("cycle")
    j = j + 1
}
live = gc.liveCount("Node")
last = gc.stats()["lastCollect"]
assert(live == 0, %"explicit cycle collect must reclaim the island: live={live} rounds={last['rounds']} freed={last['freed']} state={last['state']}")
println("PASS explicit cycle collect reclaims the island")
