#!al
# Section 12.4, child containers: reading a child container out of an
# observed container gives the child the same observers, and every element
# read on the child then raises one read event with container=child.
# The child list holds integers only on purpose: a list that receives its
# observers through this hand-out can still be in integer storage, and the
# element read must raise the event in that storage form as well.
#
# Expected:
#   events == ["root-read items", "root-read 0", "root-write set 0"]
#   (the child carries the same observers, so its element read raises one
#   read event; the callback is the parent's, hence the "root-read" label)

d = {"items": [1, 2]}
events = []
d.observeRead(function(c, k) {
    events.append("root-read " + str(k))
})
d.observeWrite(function(c, op, k, v, old) {
    events.append("root-write " + op + " " + str(k))
})

child = d["items"]     # hand-out: the child gains the same observers
x = child[0]           # element read on the child: one read event
child[0] = 9           # element write on the child: one write event

assert(len(events) == 3, "expected three events, got " + str(events))
assert(events[0] == "root-read items", "hand-out read event, got " + str(events))
assert(events[1] == "root-read 0",
    "child element read raises a read event, got " + str(events))
assert(events[2] == "root-write set 0",
    "child element write raises the child's write event, got " + str(events))
