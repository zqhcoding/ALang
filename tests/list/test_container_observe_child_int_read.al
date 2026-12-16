#!al
# Trackable containers: a list child of a tracked parent can still be in
# integer storage when it receives the parent's observers. An element read on
# that child raises the read event with the child as the container, whichever
# path handed the child out (a read of the parent or a write into the parent)
# and however deep the chain is. Each event of the first container names its
# key and whether the container is the parent.

d = {"items": [1, 2]}
events = []
d.observeRead(function(c, k) {
    events.append("read " + str(k) + " parent=" + str(id(c) == id(d)))
})
d.observeWrite(function(c, op, k, nv, old) {
    events.append("write " + op + " " + str(k) + " parent=" + str(id(c) == id(d)))
})

child = d["items"]
assert(len(events) == 1 && events[0] == "read items parent=true", "hand-out read event, got " + str(events))
events.clear()
x = child[0]
y = child[1]
assert(len(events) == 2 && events[0] == "read 0 parent=false" && events[1] == "read 1 parent=false",
       "element reads on an integer-storage child raise events, got " + str(events))
events.clear()
n = len(child)
assert(len(events) == 1 && events[0] == "read #len parent=false",
       "len of the child raises one #len event, got " + str(events))
events.clear()
total = 0
for i : range(50) {
    total = total + child[0]
}
assert(len(events) == 50 && total == 50,
       "a loop of element reads raises one event per read, got " + str(len(events)) + " events")
events.clear()
child[0] = 9
assert(len(events) == 1 && events[0] == "write set 0 parent=false",
       "an element write on the child raises the child's write event, got " + str(events))

w = {}
wEvents = []
w.observeRead(function(c, k) {
    wEvents.append("read " + str(k))
})
w.observeWrite(function(c, op, k, nv, old) {
    wEvents.append("write " + op + " " + str(k))
})
w["items"] = [1, 2]
assert(len(wEvents) == 1 && wEvents[0] == "write add items", "write into the tracked parent, got " + str(wEvents))
wEvents.clear()
wChild = w["items"]
x = wChild[0]
assert(len(wEvents) == 2 && wEvents[0] == "read items" && wEvents[1] == "read 0",
       "a child written into a tracked parent carries the observers, got " + str(wEvents))

deep = {"a": {"b": [1, 2]}}
deepEvents = []
deep.observeRead(function(c, k) {
    deepEvents.append("read " + str(k))
})
mid = deep["a"]
leaf = mid["b"]
x = leaf[0]
assert(len(deepEvents) == 3 && deepEvents[0] == "read a" && deepEvents[1] == "read b" && deepEvents[2] == "read 0",
       "observers reach an integer-storage list two levels down, got " + str(deepEvents))

mixed = {"items": ["a", "b"]}
mixedEvents = []
mixed.observeRead(function(c, k) {
    mixedEvents.append("read " + str(k))
})
mixedChild = mixed["items"]
x = mixedChild[0]
assert(len(mixedEvents) == 2 && mixedEvents[0] == "read items" && mixedEvents[1] == "read 0",
       "a child outside integer storage raises the same events, got " + str(mixedEvents))
