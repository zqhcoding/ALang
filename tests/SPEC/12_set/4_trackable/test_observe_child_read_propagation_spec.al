#!al
# Section 12.4, child containers: reading a child container out of an
# observed container gives the child the same observers, and every element
# read on the child then raises one read event with container=child. The
# write side propagates (a child element write raises the child's write
# event), but the read side does not: after the hand-out, an element read
# on the child raises no read event at all.
#
# Observed (2026-12-16, deployed binary):
#   events == ["root-read items", "root-write set 0"]
#   (the child element read raises nothing; the child element write does)
# Expected:
#   events == ["root-read items", "child-read 0", "root-write set 0"]
#   (the child carries the same observers, so its element read raises one
#   read event with container=child and key=0)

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
assert(events[1] == "child-read 0" || events[1] == "read 0",
    "child element read raises a read event, got " + str(events))
assert(events[2] == "root-write set 0" || events[2] == "write set 0",
    "child element write raises the child's write event, got " + str(events))
