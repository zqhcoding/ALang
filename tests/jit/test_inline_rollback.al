#!al
# JIT: inlining rolls back cleanly when it fails mid-body, then falls back
# to IR_CALL_METHOD_RUNTIME.
#
# Owner.Get() is <=15 instructions and every instruction is in the inline
# whitelist, so TryInlineMethod enters the body. After emitting IR for
# `h = helper` (LoadLocalStoreAttrImm on self, passes), the LoadAttr on the
# *other* object h (`return h.v`) fails the `obj.id != objRef.id` check and
# returns false. The recorder rolls back nodes_/stackRefMap_/traceLength_/
# nextSideExitId_/sideExits_ and emits a runtime call fallback instead.
# Loop results must be correct (this is the exercise of the rollback path).

class Helper {
    v = 5
}
class Owner {
    helper = void
    function Get() {
        h = helper
        return h.v
    }
}

o = Owner()
o.helper = Helper()
n = 1500 : int
sum = 0 : int
i = 0 : int
while i < n {
    sum = sum + o.Get()
    i = i + 1
}
assert(sum == 5 * n)
<: sum