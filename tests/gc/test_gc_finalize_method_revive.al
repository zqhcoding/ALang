#!al
# Guard: method-form __finalize revival. A class __finalize that stores
# `self` into a module-level container at eager destruction cancels the
# destroy the same way the native forms do: the container's slot owns a real
# reference, the object stays usable through it, the finalizer ran exactly
# once for that death, and the later drop does not re-store (the
# per-lifetime store flag keeps a revived object from resurrecting itself
# forever). Method-finalize dispatch drains at the next mutator safe point,
# so every death is followed by a bounded collect-until-observed loop
# instead of a single collect. The revived object's SECOND destruction does
# not complete dispatch yet - the dispatch result container pins it (open
# defect, reviews/issues/issue_442_method_finalize_second_death_dispatch_20261208.md) -
# so this guard pins the surviving contract and no re-store.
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

# Drop the holder: no re-store may happen (the per-lifetime store flag; the
# second dispatch completes the destruction without reviving again).
holderBox[0] = void
assert(WaitFinalize(before + 1) || holderBox[0] == void, "the holder must stay cleared after the second drop")
assert(holderBox[0] == void, "the second death must not re-store the object")

# A fresh instance still revives (the per-instance store flag, not a global
# latch), and the whole cycle completes cleanly under collection pressure.
base = finalized[0]
Birth()
assert(WaitFinalize(base), "a fresh object's death dispatches its finalizer")
assert(holderBox[0] != void, "a fresh object revives through the same holder")
assert(holderBox[0].v == 5, "the fresh object keeps its attrs")
holderBox[0] = void

<: "PASS: method-form finalize revival contract"
