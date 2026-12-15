#!al
# Guard: the module API write entry points ListAppend, DictPut and SetAdd
# raise the same write events as the interpreter paths when the container
# comes from the caller and carries an observer. The callbacks run inside
# the native call.

import api_probe_mod as probe

l = []
lEvents = []
l.observeWrite(function(c, op, key, nv) {
    lEvents.append(op + ":" + str(key) + "=" + str(nv))
})
probe.listConsume(l)
assert(len(lEvents) == 1 && lEvents[0] == "append:0=pushed-by-native",
       "ListAppend raises the append event, got " + str(lEvents))
assert(len(l) == 1 && l[0] == "pushed-by-native", "ListAppend stored the element, got " + str(l))

d = {}
dEvents = []
d.observeWrite(function(c, op, key, nv) {
    dEvents.append(op + ":" + str(key) + "=" + str(nv))
})
probe.dictPutInto(d)
assert(len(dEvents) == 1 && dEvents[0] == "add:put-by-native=77",
       "DictPut on a new key raises the add event, got " + str(dEvents))
assert(d["put-by-native"] == 77, "DictPut stored the entry, got " + str(d["put-by-native"]))
dEvents.clear()
probe.dictPutInto(d)
assert(len(dEvents) == 1 && dEvents[0] == "set:put-by-native=77",
       "DictPut on an existing key raises the set event, got " + str(dEvents))

s = set()
sEvents = []
s.observeWrite(function(c, op, key, nv) {
    sEvents.append(op + ":" + str(key) + "=" + str(nv))
})
probe.setAddInto(s)
assert(len(sEvents) == 1 && sEvents[0] == "add:78=78", "SetAdd raises the add event, got " + str(sEvents))
assert(s.contains(78), "SetAdd stored the element")
sEvents.clear()
probe.setAddInto(s)
assert(len(sEvents) == 0, "a repeated native add of the same element raises no event, got " + str(sEvents))
