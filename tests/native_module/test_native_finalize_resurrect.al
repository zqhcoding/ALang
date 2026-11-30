#!al
# Guard: native __finalize resurrection contract (module_api registered
# form). A native finalizer that re-references the dying object cancels the
# destroy: the new references (RetainObject unit or attribute slots that own
# real references) lift the refcount past zero and the object stays usable
# through them; the finalizer still runs exactly once per lifetime, and the
# destroy completes cleanly once those references are dropped again.
import testNativeMod
import gc

# Form 1: RetainObject self-store. The finalizer takes a real reference on
# the dying object and stores it into the holder; the script reads it back.
holder = testNativeMod.make_resurrect_obj()
holder.obj = void
gc.collect("full")
assert(holder.finalized == 1, %"the native finalizer must have run, got finalized={holder.finalized}")
assert(holder.resurrected != void, "the resurrected object must be stored into the holder")
assert(holder.resurrected.value == 7, %"resurrected object must keep its attrs, got: {holder.resurrected.value}")

# The resurrected object survives further collection pressure.
gc.collect("full")
gc.collect("full")
assert(holder.resurrected.value == 7, %"resurrected object must survive later collections, got: {holder.resurrected.value}")

# The finalizer ran exactly once for that lifetime: the retainer unit goes
# back to the module side, the stored attribute is cleared, and the destroy
# completes without a second dispatch (no double finalize, no crash).
res = holder.resurrected
holder.resurrected = void
testNativeMod.release_resurrected(res)
res = void
gc.collect("full")
gc.collect("full")

# Form 2: SetAttrBorrow self-store. The stored attribute slots own real
# references, so the object resurrects the same way and stays callable
# through the holder; the self-referencing attribute makes it a one-node
# cycle (uncollectable in pure rc mode, like any user-made cycle) until the
# script clears it.
holder2 = testNativeMod.make_selfstore_obj()
holder2.obj = void
gc.collect("full")
assert(holder2.resurrected != void, "the self-stored object must be stored into the holder")
assert(holder2.resurrected.value == 9, %"self-stored object must keep its attrs, got: {holder2.resurrected.value}")
assert(holder2.resurrected.selfref == holder2.resurrected, "the self-reference must point at the object itself")

# Clear the self-cycle and the holder slot: the destroy completes cleanly
# (finalizer already ran - no second dispatch, no dangling).
holder2.resurrected.selfref = void
holder2.resurrected = void
gc.collect("full")
gc.collect("full")

<: "PASS: native finalize resurrection contract"
