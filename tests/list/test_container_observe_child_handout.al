#!al
# Trackable containers: a child container handed out of a tracked list
# carries the list's observers, whichever read form hands it out. The
# subscript form always did. Every form that gives an element to the
# program does the same now: for-in, map(), filter(), reduce(), iter()
# with next(), reversed(), first(), last(), enumerate(), zip() and the
# built-in map() and filter(). Each case starts from a fresh tracked list
# with one child list, hands the child out and reads its element 0. The
# parent raises "read 0" and the child raises its own "read 0".

events = []

function Track(lst) {
    events.clear()
    lst.observeRead(function(c, k) {
        events.append("read " + str(k) + " parent=" + str(id(c) == id(lst)))
    })
    lst.observeWrite(function(c, op, k, nv, old) {
        events.append("write " + op + " " + str(k) + " parent=" + str(id(c) == id(lst)))
    })
}

function HandedOut() {
    return len(events) == 2 && events[0] == "read 0 parent=true" && events[1] == "read 0 parent=false"
}

lst = [[1, 2]]
Track(lst)
for v : lst {
    x = v[0]
}
assert(HandedOut(), "for-in hand-out, got " + str(events))

lst = [[1, 2]]
Track(lst)
m = lst.map(function(v) { return v[0] })
assert(HandedOut(), "map() hand-out, got " + str(events))

lst = [[1, 2]]
Track(lst)
m = lst.filter(function(v) { return v[0] > 0 })
assert(HandedOut(), "filter() hand-out, got " + str(events))

lst = [[1, 2]]
Track(lst)
m = lst.reduce(function(acc, v) { return acc + v[0] }, 0)
assert(HandedOut() && m == 1, "reduce() with an initial value hands the element to the callback, got " + str(events))

# Without an initial value the first element becomes the accumulator.
lst = [[1, 2]]
Track(lst)
acc = lst.reduce(function(a, v) { return a })
x = acc[0]
assert(HandedOut(), "reduce() without an initial value hands the first element out, got " + str(events))

lst = [[1, 2]]
Track(lst)
it = iter(lst)
v = next(it)
x = v[0]
assert(HandedOut(), "iter()/next() hand-out, got " + str(events))

lst = [[1, 2]]
Track(lst)
for v : reversed(lst) {
    x = v[0]
}
assert(HandedOut(), "reversed() hand-out, got " + str(events))

lst = [[1, 2]]
Track(lst)
v = lst.first()
x = v[0]
assert(HandedOut(), "first() hand-out, got " + str(events))

lst = [[1, 2]]
Track(lst)
v = lst.last()
x = v[0]
assert(HandedOut(), "last() hand-out, got " + str(events))

lst = [[1, 2]]
Track(lst)
for p : enumerate(lst) {
    x = p[1][0]
}
assert(HandedOut(), "enumerate() hand-out, got " + str(events))

lst = [[1, 2]]
Track(lst)
for p : zip(lst, [9]) {
    x = p[0][0]
}
assert(HandedOut(), "zip() hand-out, got " + str(events))

lst = [[1, 2]]
Track(lst)
for v : map(function(v) { return v }, lst) {
    x = v[0]
}
assert(HandedOut(), "built-in map() hand-out, got " + str(events))

lst = [[1, 2]]
Track(lst)
for v : filter(function(v) { return true }, lst) {
    x = v[0]
}
assert(HandedOut(), "built-in filter() hand-out, got " + str(events))

# The hand-out does not depend on integer storage.
lst = [["a", "b"]]
Track(lst)
v = lst.first()
x = v[0]
assert(HandedOut(), "hand-out of a string list, got " + str(events))

# An element write on the handed-out child raises the child's write event.
lst = [[1, 2]]
Track(lst)
v = lst.first()
v[1] = 9
assert(len(events) == 2 && events[0] == "read 0 parent=true" && events[1] == "write set 1 parent=false",
       "write on a handed-out child, got " + str(events))

# Two levels: every row handed out by the loop carries the observers, so the
# cells inside each row are observed as well.
lst = [[{"n": 1}, {"n": 2}]]
Track(lst)
total = 0
for row : lst {
    for cell : row {
        total = total + cell["n"]
    }
}
assert(total == 3, "two-level walk reads every cell, got " + str(total))
assert(len(events) == 5 && events[0] == "read 0 parent=true" && events[1] == "read 0 parent=false" &&
       events[2] == "read n parent=false" && events[3] == "read 1 parent=false" && events[4] == "read n parent=false",
       "two-level walk raises the events of the rows and the cells, got " + str(events))

# A child with its own observer keeps it: the list's observer is not attached.
# The list is filled by append so that no other read touches the child.
ownEvents = []
child = [1, 2]
child.observeRead(function(c, k) {
    ownEvents.append("own " + str(k))
})
lst = []
lst.append(child)
Track(lst)
v = lst.first()
x = v[0]
assert(len(events) == 1 && events[0] == "read 0 parent=true",
       "a child with its own observer does not receive the list's, got " + str(events))
assert(len(ownEvents) == 1 && ownEvents[0] == "own 0", "the child's own observer stays in effect, got " + str(ownEvents))

# The child's observers stay after the list's observer is removed.
lst = [[1, 2]]
Track(lst)
v = lst.first()
lst.observeRead(void)
events.clear()
x = v[0]
assert(len(events) == 1 && events[0] == "read 0 parent=false",
       "the child keeps its observers after the list's observer is removed, got " + str(events))
