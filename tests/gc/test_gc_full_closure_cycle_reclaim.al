#!al
# Full-mode closure-capture cycle reclaim: a container holding a closure that
# captures the container back forms a two-party cycle whose heap-side edges
# are invisible to the island verdict - the container's rc unit sits in the
# closure's closed upvalue (C++ memory) and the closure's rc unit sits in the
# container's callable slot. The verdict now records the closure-through
# edges (an unmarked member's closure makes the hold island-internal) and the
# sweep reaps the dead upvalues between the slot-clearing cascade and the
# free, so the pair dies together instead of lingering forever.
# Covers the list, dict and instance shapes; asserts convergence within a
# bounded number of explicit full rounds (the round completes at the next
# safepoint, so each check churns a safepoint and settles before reading).
import gc
import time

class Holder {
    fn = void
}

function MakeListCycle() {
    box = [0]
    box.append(function() {
        return len(box)
    })
    return box
}

function MakeDictCycle() {
    box = {"n": 0}
    box["fn"] = function() {
        return box["n"]
    }
    return box
}

function MakeInstanceCycle() {
    box = Holder()
    box.fn = function() {
        return box
    }
    return box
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
while i < 800 {
    kept.append(MakeListCycle())
    kept.append(MakeDictCycle())
    kept.append(MakeInstanceCycle())
    i += 1
}
kept = void

live = -1
r = 0
while r < 8 {
    Churn(200)
    gc.collect("full")
    time.sleep(0.05)
    live = gc.stats()["live"]
    if live <= base + 12 {
        break
    }
    r += 1
}
assert(live <= base + 12, "closure-capture cycles must be reclaimed by explicit full rounds: base=" + str(base) + " live=" + str(live) + " rounds=" + str(r + 1))

print("full-mode closure-cycle reclaim guard complete")
