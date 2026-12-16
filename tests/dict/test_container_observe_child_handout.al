#!al
# Trackable containers: a child container handed out of a tracked dict
# carries the dict's observers, whichever read form hands it out. The
# subscript form always did. The dot-read, get(), values(), items() and the
# values that map(), filter() and reduce() pass to their callbacks do the
# same now. Each case starts from a fresh tracked dict with one child list
# under the key "items", hands the child out and reads its element 0. The
# parent raises "read items" and the child raises its own "read 0".

events = []

function Track(d) {
    events.clear()
    d.observeRead(function(c, k) {
        events.append("read " + str(k) + " parent=" + str(id(c) == id(d)))
    })
    d.observeWrite(function(c, op, k, nv, old) {
        events.append("write " + op + " " + str(k) + " parent=" + str(id(c) == id(d)))
    })
}

function HandedOut() {
    return len(events) == 2 && events[0] == "read items parent=true" && events[1] == "read 0 parent=false"
}

d = {"items": [1, 2]}
Track(d)
child = d.items
x = child[0]
assert(HandedOut(), "dot-read hand-out, got " + str(events))

# An element write on the handed-out child raises the child's write event.
child[1] = 9
assert(len(events) == 3 && events[2] == "write set 1 parent=false",
       "write on a child handed out by the dot-read, got " + str(events))

d = {"items": [1, 2]}
Track(d)
child = d.get("items")
x = child[0]
assert(HandedOut(), "get() hand-out, got " + str(events))

# A missing key raises the parent's event and hands out the default value. The
# default is not an element of the dict, so a container default gets no observers.
d = {"items": [1, 2]}
Track(d)
fallback = [1, 2]
missing = d.get("missing", fallback)
x = missing[0]
assert(x == 1 && len(events) == 1 && events[0] == "read missing parent=true",
       "get() of a missing key, got " + str(events))

d = {"items": [1, 2]}
Track(d)
for v : d.values() {
    x = v[0]
}
assert(HandedOut(), "values() hand-out, got " + str(events))

d = {"items": [1, 2]}
Track(d)
for p : d.items() {
    x = p[1][0]
}
assert(HandedOut(), "items() hand-out, got " + str(events))

d = {"items": [1, 2]}
Track(d)
m = d.map(function(k, v) { return v[0] })
assert(HandedOut() && m["items"] == 1, "map() hand-out, got " + str(events))

d = {"items": [1, 2]}
Track(d)
m = d.filter(function(k, v) { return v[0] > 0 })
assert(HandedOut() && m.len == 1, "filter() hand-out, got " + str(events))

d = {"items": [1, 2]}
Track(d)
m = d.reduce(function(acc, k, v) { return acc + v[0] }, 0)
assert(HandedOut() && m == 1, "reduce() with an initial value hands the value to the callback, got " + str(events))

# Without an initial value the first value becomes the accumulator.
d = {"items": [1, 2]}
Track(d)
acc = d.reduce(function(a, k, v) { return a })
x = acc[0]
assert(HandedOut(), "reduce() without an initial value hands the first value out, got " + str(events))

# The hand-out does not depend on integer storage.
d = {"items": ["a", "b"]}
Track(d)
child = d.items
x = child[0]
assert(HandedOut(), "hand-out of a string list, got " + str(events))

# Two levels: the rows handed out by the loop carry the observers, so the
# fields inside each row are observed as well.
state = {"rows": [{"name": "a"}, {"name": "b"}]}
Track(state)
names = []
for row : state["rows"] {
    names.append(row["name"])
}
assert(names.len == 2 && names[0] == "a" && names[1] == "b", "the two-level walk reads every name, got " + str(names))
assert(len(events) == 5 && events[0] == "read rows parent=true" && events[1] == "read 0 parent=false" &&
       events[2] == "read name parent=false" && events[3] == "read 1 parent=false" &&
       events[4] == "read name parent=false",
       "the two-level walk raises the events of the rows and the fields, got " + str(events))

# A field write inside a row that the loop handed out raises the row's event.
events.clear()
state["rows"][0]["name"] = "c"
assert(len(events) == 3 && events[0] == "read rows parent=true" && events[1] == "read 0 parent=false" &&
       events[2] == "write set name parent=false",
       "write inside a row handed out by the loop, got " + str(events))
assert(state["rows"][0]["name"] == "c", "the field write takes effect")

# A child with its own observer keeps it: the dict's observer is not attached.
# The dict is filled by a write so that no other read touches the child.
ownEvents = []
child = [1, 2]
child.observeRead(function(c, k) {
    ownEvents.append("own " + str(k))
})
d = {}
d["items"] = child
Track(d)
v = d.get("items")
x = v[0]
assert(len(events) == 1 && events[0] == "read items parent=true",
       "a child with its own observer does not receive the dict's, got " + str(events))
assert(len(ownEvents) == 1 && ownEvents[0] == "own 0", "the child's own observer stays in effect, got " + str(ownEvents))

# The child's observers stay after the dict's observer is removed.
d = {"items": [1, 2]}
Track(d)
v = d.get("items")
d.observeRead(void)
events.clear()
x = v[0]
assert(len(events) == 1 && events[0] == "read 0 parent=false",
       "the child keeps its observers after the dict's observer is removed, got " + str(events))
