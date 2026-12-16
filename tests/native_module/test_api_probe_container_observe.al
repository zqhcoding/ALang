#!al
# Guard: the module API write entry points ListAppend, DictPut and SetAdd
# raise the same write events as the interpreter paths when the container
# comes from the caller and carries an observer. The callbacks run inside
# the native call. The read entry points ListLen and ListGet raise the same
# read events as len and a subscript read, and a child container they hand
# out receives the observers.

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

r = [10, 20, 30]
rEvents = []
r.observeRead(function(c, key) {
    rEvents.append(str(key))
})
total = probe.listReadSum(r)
assert(total == 60, "ListGet returned every element, got sum " + str(total))
assert(len(rEvents) == 4 && rEvents[0] == "#len" && rEvents[1] == "0" && rEvents[2] == "1" && rEvents[3] == "2",
       "ListLen raises #len and ListGet one event per index, got " + str(rEvents))
rEvents.clear()
missing = probe.listGetAt(r, 9)
assert(missing == void, "an out-of-range native read returns void, got " + str(missing))
assert(len(rEvents) == 0, "an out-of-range native read raises no event, got " + str(rEvents))

holder = [[1, 2]]
holderEvents = []
holder.observeRead(function(c, key) {
    holderEvents.append(str(key))
})
nativeChild = probe.listGetAt(holder, 0)
assert(len(holderEvents) == 1 && holderEvents[0] == "0", "ListGet raises the element event, got " + str(holderEvents))
holderEvents.clear()
x = nativeChild[0]
n = len(nativeChild)
assert(len(holderEvents) == 2 && holderEvents[0] == "0" && holderEvents[1] == "#len",
       "a child handed out by a native read carries the observers, got " + str(holderEvents))

p = {"items": [1, 2]}
pEvents = []
p.observeRead(function(c, key) {
    pEvents.append(str(key))
})
pChild = p["items"]
pEvents.clear()
childSum = probe.listReadSum(pChild)
assert(childSum == 3, "ListGet read the child elements, got sum " + str(childSum))
assert(len(pEvents) == 3 && pEvents[0] == "#len" && pEvents[1] == "0" && pEvents[2] == "1",
       "a native read of a child that received observers by propagation raises events, got " + str(pEvents))
