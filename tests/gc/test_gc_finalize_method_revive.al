#!al
# Guard: method-form __finalize revival. A class __finalize that stores
# `self` into a module-level container at eager destruction cancels the
# destroy the same way the native forms do: the container's slot owns a real
# reference, the object stays usable through it, and the finalizer ran
# exactly once for that lifetime. Method-finalize dispatch drains at the
# next mutator safe point, so every death is followed by a bounded
# collect-until-observed loop instead of a single collect. Dropping the
# holder afterwards is the object's second death: it destroys the object
# without running the finalizer again (one run per lifetime) and nothing
# re-stores the object.
import gc

holderBox = [void]
finalized = [0]

class ReviveMe {
    v = 0
    storedOnce = false
    function __finalize() {
        finalized[0] = finalized[0] + 1
        if !self.storedOnce {
            self.storedOnce = true
            holderBox[0] = self
        }
    }
    function bump(n) {
        self.v = self.v + n
        return self.v
    }
}

function WaitFinalize(base) {
    i = 0
    while i < 50 {
        if finalized[0] > base {
            return true
        }
        gc.collect("full")
        i += 1
    }
    return finalized[0] > base
}

function Birth() {
    r = ReviveMe()
    r.v = 5
    return [r]
}

gc.collect("full")
base = finalized[0]
birth = Birth()
assert(birth[0].bump(0) == 5, "the object must be usable before its first death")
before = finalized[0]
birth = void
assert(WaitFinalize(before), "the first death must dispatch the finalizer")

assert(holderBox[0] != void, "the first death must revive the object into the holder")
assert(holderBox[0].v == 5, %"the revived object must keep its attrs, got: {holderBox[0].v}")
assert(finalized[0] == before + 1, %"exactly one finalize run for the first death, got: {finalized[0]}")

# Collection pressure must not re-run the finalizer while the holder keeps
# the object alive.
gc.collect("full")
gc.collect("full")
assert(holderBox[0].v == 5, "the revived object must survive further collections")
assert(finalized[0] == before + 1, "no second finalize while the holder pins the object")
assert(holderBox[0].bump(2) == 7, "the revived object must stay fully usable")
revivedRef = weakref(holderBox[0])

# Drop the holder: the second death destroys the revived object without
# running the finalizer again, and nothing re-stores it.
holderBox[0] = void
assert(!WaitFinalize(before + 1), %"the second death must not run the finalizer again, got: {finalized[0]}")
assert(finalized[0] == before + 1, %"exactly one finalize run per object lifetime, got: {finalized[0]}")
assert(holderBox[0] == void, "the second death must not re-store the object")
assert(revivedRef.get() == void, "the revived object must be destroyed after its second death")

# A fresh instance still revives (the per-instance store flag, not a global
# latch), and the whole cycle completes cleanly under collection pressure.
base = finalized[0]
Birth()
assert(WaitFinalize(base), "a fresh object's death dispatches its finalizer")
assert(holderBox[0] != void, "a fresh object revives through the same holder")
assert(holderBox[0].v == 5, "the fresh object keeps its attrs")
holderBox[0] = void

<: "PASS: method-form finalize revival contract"
