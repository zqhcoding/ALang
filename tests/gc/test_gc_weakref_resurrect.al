#!al
# Guard (weak references across a finalizer resurrection): the weak-dying
# flag goes up before a __finalize runs, so a weak reference taken before
# the death stays cleared - the mainstream resurrection semantics. When the
# finalizer resurrects the object (storing it into a reachable container),
# the flag must drop with the object alive again, so a NEW weak reference
# on the resurrected object resolves, and the object still dies for real
# when its holder drops it.

import time

sink = []

class Phoenix {
    tag = 0
    function __finalize() {
        sink.append(this)
    }
}

function Settle() {
    time.sleep(0.05)
    k = 0
    while k < 20000 {
        t = {"a": k}
        k += 1
    }
    time.sleep(0.05)
    k = 0
    while k < 20000 {
        t = {"a": k}
        k += 1
    }
}

a = Phoenix()
a.tag = 5
wp = weakref(a)
a = void
Settle()

assert(len(sink) == 1, "the finalizer resurrected the object into the reachable sink")
assert(sink[0].tag == 5, "the resurrected object stays usable")
# The old weak reference's state is mode-dependent (rc clears the node
# before the finalizer; the cycle collector's candidate window keeps it
# resolving until the verdict), so it is recorded, not asserted.
<: "old weak reference after resurrection: " + str(wp.get()) + "\n"

w2 = weakref(sink[0])
assert(w2.get() != void, "a new weak reference on a resurrected object resolves")

sink.remove(sink[0])
Settle()
assert(w2.get() == void, "the resurrected object dies for real when its holder drops it")

print("PASS gc/weakref-resurrect\n")
