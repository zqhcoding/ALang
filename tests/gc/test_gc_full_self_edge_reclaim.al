#!al
# Full-mode self-reference reclaim: an instance whose attribute slot holds
# itself is a closed island (the self-reference is an island-internal edge).
# The batch island verdict used to drop self-edges, so the instance looked
# holder-less (proven C++-held) and stayed reachable forever; the verdict
# records the self-edge and the component closes. The guard asserts the
# reclamation lands within a bounded number of explicit full rounds
# (newborn grace may hold the first round).
import gc
import time

class Node {
    link = void
}

function MakeSelfNode() {
    n = Node()
    n.link = n
    return n
}

function Churn(n) {
    k = 0
    while k < n {
        t = {"a": k}
        k += 1
    }
    return n
}

Churn(20)
base = gc.stats()["live"]

kept = []
i = 0
while i < 2000 {
    kept.append(MakeSelfNode())
    i += 1
}
kept = void

live = -1
r = 0
while r < 6 {
    # The explicit round runs at the next safepoint: allocation churn gives
    # the requested round a safepoint to run at, and the settle lets its
    # frees land before the live count is read.
    Churn(200)
    gc.collect("full")
    time.sleep(0.05)
    live = gc.stats()["live"]
    if live <= base + 8 {
        break
    }
    r += 1
}
assert(live <= base + 8, "self-referencing instances must be reclaimed by explicit full rounds: base=" + str(base) + " live=" + str(live) + " rounds=" + str(r + 1))

print("full-mode self-edge reclaim guard complete")
