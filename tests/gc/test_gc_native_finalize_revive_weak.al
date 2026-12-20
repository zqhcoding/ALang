#!al
# Guard: a native __finalize that revives its object must clear the weak-dying
# flag it inherited from the claim-deferred destroy, so weak references taken
# AFTER the revival upgrade normally (the mainstream resurrection semantics:
# the pre-death weak refs stay cleared, new ones land). The sweep-leg native
# revive branch was the one revive path that left the flag raised.
import gc

class R {
    v = 5
    function __finalize() {
        holder[0] = self
    }
}
holder = [void]
r = R()
r = void
gc.collect("full")
assert(holder[0] != void, "the finalizer must revive the object")
assert(holder[0].v == 5, "the revived object keeps its attrs")

w = weakref(holder[0])
assert(w.get() != void, "weakref upgrade against a revived object must land")
live = R()
w2 = weakref(live)
assert(w2.get() != void, "weakrefs against fresh objects still land")
live = void

holder[0] = void
gc.collect("full")
print("PASS native finalize revive weak flag")
