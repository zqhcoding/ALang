#!al
# Guard: the module API's container Set writes (append, dict entry, set add)
# raise the same write events as the interpreter paths when the container
# comes from the caller and carries an observer. The callbacks run inside
# the native call. The read entry points Len, Get, the Iter/Next walk and
# the attribute read of a dict entry raise the same read events as len and a
# subscript read, and a child container they hand out receives the observers.

import api_probe_mod as probe

l = []
lEvents = []
l.observeWrite(function(c, op, key, nv) {
    lEvents.append(op + ":" + str(key) + "=" + str(nv))
})
probe.listConsume(l)
assert(len(lEvents) == 1 && lEvents[0] == "append:0=pushed-by-native",
       "the native append raises the append event, got " + str(lEvents))
assert(len(l) == 1 && l[0] == "pushed-by-native", "the native append stored the element, got " + str(l))

d = {}
dEvents = []
d.observeWrite(function(c, op, key, nv) {
    dEvents.append(op + ":" + str(key) + "=" + str(nv))
})
probe.dictPutInto(d)
assert(len(dEvents) == 1 && dEvents[0] == "add:put-by-native=77",
       "the native dict write on a new key raises the add event, got " + str(dEvents))
assert(d["put-by-native"] == 77, "the native dict write stored the entry, got " + str(d["put-by-native"]))
dEvents.clear()
probe.dictPutInto(d)
assert(len(dEvents) == 1 && dEvents[0] == "set:put-by-native=77",
       "the native dict write on an existing key raises the set event, got " + str(dEvents))

s = set()
sEvents = []
s.observeWrite(function(c, op, key, nv) {
    sEvents.append(op + ":" + str(key) + "=" + str(nv))
})
probe.setAddInto(s)
assert(len(sEvents) == 1 && sEvents[0] == "add:78=78", "the native set add raises the add event, got " + str(sEvents))
assert(s.contains(78), "the native set add stored the element")
sEvents.clear()
probe.setAddInto(s)
assert(len(sEvents) == 0, "a repeated native add of the same element raises no event, got " + str(sEvents))

r = [10, 20, 30]
rEvents = []
r.observeRead(function(c, key) {
    rEvents.append(str(key))
})
total = probe.listReadSum(r)
assert(total == 60, "the native read returned every element, got sum " + str(total))
assert(len(rEvents) == 4 && rEvents[0] == "#len" && rEvents[1] == "0" && rEvents[2] == "1" && rEvents[3] == "2",
       "Len raises #len and Get one event per index, got " + str(rEvents))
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
assert(len(holderEvents) == 1 && holderEvents[0] == "0", "Get raises the element event, got " + str(holderEvents))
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
assert(childSum == 3, "Get read the child elements, got sum " + str(childSum))
assert(len(pEvents) == 3 && pEvents[0] == "#len" && pEvents[1] == "0" && pEvents[2] == "1",
       "a native read of a child that received observers by propagation raises events, got " + str(pEvents))

# The Iter/Next walk hands each element to the native callback. The element read
# raises the event, and a child container handed out this way receives the
# observers of its parent.
li = [[1, 2]]
liEvents = []
li.observeRead(function(c, key) {
    liEvents.append(str(key))
})
liChild = probe.listIterChild(li)
assert(len(liEvents) == 1 && liEvents[0] == "0", "the iteration raises the element event, got " + str(liEvents))
liEvents.clear()
v = liChild[0]
n = len(liChild)
assert(len(liEvents) == 2 && liEvents[0] == "0" && liEvents[1] == "#len",
       "a child handed out by the iteration carries the observers, got " + str(liEvents))

# The dict walk does the same for the entries it hands out.
di = {"items": [1, 2]}
diEvents = []
di.observeRead(function(c, key) {
    diEvents.append(str(key))
})
diChild = probe.dictIterChild(di, "items")
assert(len(diEvents) == 1 && diEvents[0] == "items", "the iteration raises the entry event, got " + str(diEvents))
diEvents.clear()
x = diChild[1]
assert(len(diEvents) == 1 && diEvents[0] == "1", "a child handed out by the dict walk carries the observers, got " + str(diEvents))

# The attribute read of a dict entry is a container read as well.
ga = {"items": [1, 2]}
gaEvents = []
ga.observeRead(function(c, key) {
    gaEvents.append(str(key))
})
gaChild = probe.dictGetAttr(ga, "items")
assert(len(gaEvents) == 1 && gaEvents[0] == "items", "the attribute read raises the entry event, got " + str(gaEvents))
gaEvents.clear()
y = gaChild[0]
assert(len(gaEvents) == 1 && gaEvents[0] == "0", "a child handed out by the attribute read carries the observers, got " + str(gaEvents))
gaEvents.clear()
assert(probe.dictGetAttr(ga, "missing") == void, "the attribute read on a missing key returns void")
assert(len(gaEvents) == 0, "the attribute read on a missing key raises no event, got " + str(gaEvents))
