#!al
# Guard: a container handed out by clear must not keep firing the parent
# observer. pop and remove detach the removed child; clear removes every
# child at once and must apply the same rule, or the cleared children stay
# ghost event sources for the parent.
d = {"items": []}
events = []
d.observeWrite(function(c, op, k, nv, old) {
    events.append(op)
})
child = d["items"]
child.append(1)
assert(len(events) == 1, "in-container mutation must fire once: " + str(len(events)))
d.clear()
n = len(events)
child.append(2)
assert(len(events) == n, "a child removed by clear must not fire the parent observer: events grew from "
    + str(n) + " to " + str(len(events)))
println("PASS observe detach on clear")
