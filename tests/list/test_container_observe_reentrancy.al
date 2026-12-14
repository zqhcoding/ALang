#!al
# Trackable containers: while an observer callback for a container runs,
# another event raised for the same container raises RuntimeError. The
# rejection happens when the event is raised, so the operation that caused
# the event has already taken effect. Other containers can be read and
# written inside the callback, their own observers fire, and the
# container's observer keeps working after the rejected callback.

# A write inside the write callback of the same container is rejected. The
# callback reads the container first: without a read observer that read
# raises no event and is allowed.
d = {"n": 0}
d.observeWrite(function(c, op, key, nv) {
    d["n"] = d["n"] + 1
})
msg = ""
try {
    d["n"] = 5
} catch e {
    msg = str(e)
}
assert(msg.contains("cannot modify this container inside its own observeWrite callback"),
       "a write inside the write callback is rejected, got: " + msg)
assert(d["n"] == 6, "the outer write and the rejected nested write both took effect, got " + str(d["n"]))

# A read inside the read callback of the same container is rejected.
r = {"k": 1}
r.observeRead(function(c, key) {
    _ = r["k"]
})
msg = ""
try {
    _ = r["k"]
} catch e {
    msg = str(e)
}
assert(msg.contains("cannot read this container inside its own observeRead callback"),
       "a read inside the read callback is rejected, got: " + msg)

# A read of the same container inside its write callback is rejected once a
# read observer exists, because that read raises an event.
b = {"k": 1}
b.observeRead(function(c, key) {
    _ = c
})
b.observeWrite(function(c, op, key, nv) {
    _ = b["k"]
})
msg = ""
try {
    b["k"] = 2
} catch e {
    msg = str(e)
}
assert(msg.contains("cannot read this container"), "a read event inside the write callback is rejected, got: " + msg)

# Other containers stay readable and writable inside a callback, and an
# observer on the other container fires for the nested change.
other = []
otherEvents = []
other.observeWrite(function(c, op, key, nv) {
    otherEvents.append(op)
})
src = {"a": 1}
src.observeWrite(function(c, op, key, nv) {
    other.append(op)
})
src["a"] = 2
assert(len(other) == 1 && other[0] == "set", "the callback wrote another container, got " + str(other))
assert(len(otherEvents) == 1 && otherEvents[0] == "append", "the observer of the other container fired, got " +
        str(otherEvents))

# A write callback may read an element of its own container when no read
# observer exists.
p = {"k": 1, "z": 9}
pSeen = []
p.observeWrite(function(c, op, key, nv) {
    pSeen.append(c["z"])
})
p["k"] = 2
assert(len(pSeen) == 1 && pSeen[0] == 9, "a write callback reads its container without a read observer, got " +
        str(pSeen))

# The observer keeps working after a rejected callback: a new observer
# replaces the rejected one and receives the next write.
dEvents = []
d.observeWrite(function(c, op, key, nv) {
    dEvents.append(op + ":" + str(key))
})
d["n"] = 6
assert(len(dEvents) == 1 && dEvents[0] == "set:n", "the container still notifies after a rejected callback, got " +
        str(dEvents))
