#!al
# Guard: the native-module call boundary owns what it hands out.
#   - Call on an ALang callee that throws ends with LANG_EXCEPTION_PENDING
#     and a consumed report, and the argument clones the call registered are
#     released with it: the object handed to the callee stays collectable.
#   - the pending report presents its extension attribute names through
#     readable storage that outlives the report's consumption.
#   - Retain followed by Release round-trips a function value and a class
#     value, and Retain without an out slot reports LANG_INVALID_ARG.

import api_probe_mod as probe
import gc

# -- 1. Call on a throwing callee releases its argument clones ---------------
# A popped frame keeps its variable slots until the next call reuses it, so
# the plain ALang call below first releases that residue; what survives it
# is a reference the native call boundary failed to release.
function ReleaseResidue() {
    return 0
}
d = WeakKeyDict()
victim = {"pad": "clone-me"}
d.put(victim, 1)
thrower = function(x) {
    throw "boom"
}
status = probe.callThrowing(thrower, victim)
assert(status == 4, %"Call on a throwing callee must end LANG_EXCEPTION_PENDING, got {status}")
junk = ReleaseResidue()
victim = void
gc.collect()
assert(len(d) == 0, %"the argument handed to a throwing callee must be collectable, {len(d)} weak key(s) left")

# -- 2. Pending report attribute names stay readable -------------------------
name = probe.pendingAttrName(probe.raiseLongAttr)
assert(name == "aVeryLongExtensionAttributeName", %"the pending report must present a readable attribute name, got {name}")

# -- 3. Retain / Release round-trip ------------------------------------------
class ProbeKlass {
    function Value() {
        return 7
    }
}
fn = function(a) {
    return a + 1
}
assert(probe.retainRelease(fn) == 0, "Retain then Release of a function value must succeed")
assert(probe.retainRelease(ProbeKlass) == 0, "Retain then Release of a class value must succeed")
assert(probe.retainNullOut(fn) == 1, "Retain without an out slot must report LANG_INVALID_ARG")
print("PASS api probe call throw retain")
