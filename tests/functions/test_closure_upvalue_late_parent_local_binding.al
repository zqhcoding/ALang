# Test: closure reading a parent local assigned AFTER the closure expression
# (deferred-assignment capture shape, spec 6.7): the read must auto-resolve to
# the parent local
# (live binding) regardless of statement order, and the deferred call must see
# the assigned value. Guards the forward-local pre-scan's full-body coverage.
#
# Regression surface: pre-3b5f6131 this compiled to a misleading NameError in
# small units and silently resolved to a void module slot in large units.

class Box2 {
    n = 21
    function Top() { return n }
}

function MakeLate() {
    g = function(w) {
        return sc.Top() + w
    }
    sc = Box2()
    return g
}

f = MakeLate()
r = f(1)
assert(r == 22, "late parent local must bind live: got " + str(r))

# The same shape where the closure is stored first and invoked much later
# (the deferred-call interleaving from the field scene).
function MakeDeferred() {
    h = function(k) {
        return st.Top() * 2 + k
    }
    st = Box2()
    st.n = 5
    return h
}

h = MakeDeferred()
r2 = h(2)
assert(r2 == 12, "deferred late local must bind live: got " + str(r2))

<: "PASS test_closure_upvalue_late_parent_local_binding\n"
