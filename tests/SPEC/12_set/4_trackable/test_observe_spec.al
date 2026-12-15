#!al
# Section 12.4: observeWrite and observeRead register one observer each per
# container. A write event carries the container, the operation name, the
# key, the value, and the replaced value; a removal carries the removed
# element. Every element read raises one read event; len raises one "#len"
# event. A callback that raises an event for the same container again raises
# RuntimeError. A callback may declare fewer parameters than the event
# carries; the trailing arguments are not delivered to it.

d = {"a": 1, "b": 2}
events = []
d.observeWrite(function(c, op, key, value) {
    events.append(op + ":" + str(key) + "=" + str(value))
})
d["a"] = 10
assert(len(events) == 1 && events[0] == "set:a=10", "subscript assignment event, got " + str(events))
events.clear()
d.pop("a")
assert(len(events) == 1 && events[0] == "pop:a=10", "a removal carries the removed element, got " + str(events))
events.clear()
d.clear()
assert(len(events) == 1 && events[0] == "clear:void=void", "clear raises one void event, got " + str(events))

keys = []
d.observeRead(function(c, key) {
    keys.append(str(key))
})
d.put("k", 1)
_ = d["k"]
assert(len(keys) == 1 && keys[0] == "k", "a read raises one event with the key, got " + str(keys))
keys.clear()
_ = len(d)
assert(len(keys) == 1 && keys[0] == "#len", "len raises one #len read event, got " + str(keys))

s = set(1, 2)
setEvents = []
s.observeWrite(function(c, op, key, value) {
    setEvents.append(op + ":" + str(key) + "=" + str(value))
})
s.remove(1)
assert(len(setEvents) == 1 && setEvents[0] == "remove:1=1", "a set removal carries the removed element, got " +
        str(setEvents))

l = [1, 2]
listEvents = []
l.observeWrite(function(c, op, key, value) {
    listEvents.append(op + ":" + str(key) + "=" + str(value))
})
l.append(3)
assert(len(listEvents) == 1 && listEvents[0] == "append:2=3", "a list append names the new index, got " +
        str(listEvents))
listEvents.clear()
l.observeWrite(void)
l.append(4)
assert(len(listEvents) == 0, "observeWrite(void) removes the observer")

# A child container read out of an observed container gets the observers.
root = {"child": [1]}
childEvents = []
root.observeWrite(function(c, op, key, value) {
    childEvents.append(op)
})
child = root["child"]
child.append(2)
assert(len(childEvents) == 1 && childEvents[0] == "append", "a child container carries the parent's observers, got " +
        str(childEvents))

# Raising an event for the same container inside its callback is rejected.
re = {"n": 0}
re.observeWrite(function(c, op, key, value) {
    re["n"] = 1
})
msg = ""
try {
    re["n"] = 1
} catch e {
    msg = str(e)
}
assert(msg.contains("cannot modify this container inside its own observeWrite callback"),
       "a repeated event for the same container is rejected, got: " + msg)
