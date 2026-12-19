#!al
# Guard: the nested capture-cycle rejection must only fire on real
# un-freeable rings. Two legal shapes used to be rejected:
# 1. a grandchild capturing a grandparent-scope function while a middle scope
#    defines a same-name shadow later (the checker resolved names against the
#    check-time scope chain, inventing edges that the capture graph does not
#    have);
# 2. a grandchild reading the grandparent-scope function of the same name as
#    its own enclosing function (one real capture edge, reported as F -> F).
# The renamed control programs compile and run: the runtime capture graphs are
# identical, so the rejection depended on naming, not on real cycles.
function ShadowOuter() {
    function N() { return 1 }
    function Q() {
        function Helper() {
            return N
        }
        function N() {
            return Helper
        }
        return [Helper, N]
    }
    return Q
}
p = ShadowOuter()()
assert(str(type(p)) == "list", "shadow-shape program rejected: " + str(type(p)))

function Make() {
    function F() {
        function Inner() {
            return F
        }
        return Inner
    }
    return F
}
g = Make()()
assert(str(type(g)) == "function", "own-name grandchild shape rejected: " + str(type(g)))

println("PASS capture ring acceptance")
