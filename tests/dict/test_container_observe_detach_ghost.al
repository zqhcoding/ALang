#!al
# Guard: a container handed out by pop/remove must not keep firing the parent
# observer. The removed child used to carry the parent's observers forever, so
# mutations on the detached value were reported as parent events - a ghost
# event source for dependency trackers.
d = {"items": []}
events = []
d.observeWrite(function(c, op, k, nv, old) {
    events.append(op)
})
child = d["items"]
child.append(1)
inDict = len(events)
assert(inDict == 1, "in-dict mutation must fire once: " + str(inDict))
popped = d.pop("items")
n = len(events)
popped.append(2)
assert(len(events) == n, "a detached child must not fire the parent observer: events grew from "
    + str(n) + " to " + str(len(events)))
println("PASS observe detach ghost")
