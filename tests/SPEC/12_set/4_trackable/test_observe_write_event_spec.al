#!al
# Section 12.4 write events: the write observer receives the container, the
# operation name, the key, the value, and the replaced value. A dict write
# names the operation "add" when the key is new and "set" when it replaces
# an entry; this holds for every dict write form. Structural operations
# carry void as the replaced value. A set add of an element that is already
# a member raises no event.

d = {"a": 1}
events = []
d.observeWrite(function(c, op, key, value, oldValue) {
    events.append(op + ":" + str(key) + "=" + str(value) + "/" + str(oldValue))
})
d["a"] = 2
assert(len(events) == 1 && events[0] == "set:a=2/1", "a dict overwrite is set with the old value, got " + str(events))
events.clear()
d["b"] = 3
assert(len(events) == 1 && events[0] == "add:b=3/void", "a dict insert is add with a void old value, got " + str(events))
events.clear()
d.b = 4
assert(len(events) == 1 && events[0] == "set:b=4/3", "a dot store on an existing key is set, got " + str(events))
events.clear()
d.c = 5
assert(len(events) == 1 && events[0] == "add:c=5/void", "a dot store on a new key is add, got " + str(events))
events.clear()
d.put("c", 6)
assert(len(events) == 1 && events[0] == "set:c=6/5", "put on an existing key is set, got " + str(events))
events.clear()
d.put("e", 7)
assert(len(events) == 1 && events[0] == "add:e=7/void", "put on a new key is add, got " + str(events))
events.clear()
d.merge({"e": 8, "f": 9})
assert(len(events) == 2 && events[0] == "set:e=8/7" && events[1] == "add:f=9/void",
       "merge names each entry by key existence, got " + str(events))

l = [1, 2, 3]
listEvents = []
l.observeWrite(function(c, op, key, value, oldValue) {
    listEvents.append(op + ":" + str(key) + "=" + str(value) + "/" + str(oldValue))
})
l[1] = 20
assert(len(listEvents) == 1 && listEvents[0] == "set:1=20/2",
       "a list store carries the replaced element, got " + str(listEvents))
listEvents.clear()
l[5] = 6
assert(len(listEvents) == 1 && listEvents[0] == "set:5=6/void",
       "a gap fill has no previous element, got " + str(listEvents))
listEvents.clear()
l.append(7)
l.pop()
assert(len(listEvents) == 2 && listEvents[0] == "append:6=7/void" && listEvents[1] == "pop:6=7/void",
       "append and pop carry a void old value, got " + str(listEvents))

s = set(1, 2)
setEvents = []
s.observeWrite(function(c, op, key, value, oldValue) {
    setEvents.append(op + ":" + str(key) + "/" + str(oldValue))
})
s.add(3)
assert(len(setEvents) == 1 && setEvents[0] == "add:3/void", "a set insert is add, got " + str(setEvents))
setEvents.clear()
s.add(3)
assert(len(setEvents) == 0, "a set add of an existing member raises no event, got " + str(setEvents))
