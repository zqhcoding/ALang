#!al
# Trackable containers: every write and read entry point fires one event per
# element it touches. A removal write carries the removed element as its
# value; a write that removes several elements carries void. len() fires one
# "#len" event expressing the length dependency (no per-element events).

function Recorder() {
    events = []
    return events
}

# ---- dict writes
d = {"a": 1, "b": 2, "c": 3}
dEvents = Recorder()
d.observeWrite(function(c, op, key, nv) {
    dEvents.append(op + ":" + str(key) + "=" + str(nv))
})
d["a"] = 10
assert(len(dEvents) == 1 && dEvents[0] == "set:a=10", "dict subscript store, got " + str(dEvents))
dEvents.clear()
d.b = 20
assert(len(dEvents) == 1 && dEvents[0] == "set:b=20", "dict dot store, got " + str(dEvents))
dEvents.clear()
d.put("d", 4)
assert(len(dEvents) == 1 && dEvents[0] == "add:d=4", "dict put on a new key, got " + str(dEvents))
dEvents.clear()
d.pop("a")
assert(len(dEvents) == 1 && dEvents[0] == "pop:a=10", "dict pop carries the removed element, got " + str(dEvents))
dEvents.clear()
d.remove("b")
assert(len(dEvents) == 1 && dEvents[0] == "remove:b=20", "dict remove carries the removed element, got " + str(dEvents))
dEvents.clear()
d.merge({"z": 9})
assert(len(dEvents) == 1 && dEvents[0] == "add:z=9", "dict merge on a new key, got " + str(dEvents))
dEvents.clear()
d.clear()
assert(len(dEvents) == 1 && dEvents[0] == "clear:void=void", "dict clear removes several elements, got " + str(dEvents))

# ---- set writes
s = set(1, 2)
sEvents = Recorder()
s.observeWrite(function(c, op, key, nv) {
    sEvents.append(op + ":" + str(key) + "=" + str(nv))
})
s.add(3)
assert(len(sEvents) == 1 && sEvents[0] == "add:3=3", "set add, got " + str(sEvents))
sEvents.clear()
s.remove(1)
assert(len(sEvents) == 1 && sEvents[0] == "remove:1=1", "set remove carries the removed element, got " + str(sEvents))
sEvents.clear()
popped = s.pop()
assert((popped == 2 || popped == 3) && !s.contains(popped))
assert(len(sEvents) == 1 && sEvents[0] == %"pop:{popped}={popped}", "set pop carries the removed element, got " + str(sEvents))
sEvents.clear()
s.clear()
assert(len(sEvents) == 1 && sEvents[0] == "clear:void=void", "set clear event, got " + str(sEvents))

# ---- list writes
l = [1, 2, 3]
lEvents = Recorder()
l.observeWrite(function(c, op, key, nv) {
    lEvents.append(op + ":" + str(key) + "=" + str(nv))
})
l.append(4)
assert(len(lEvents) == 1 && lEvents[0] == "append:3=4", "list append names the new index, got " + str(lEvents))
lEvents.clear()
l[0] = 9
assert(len(lEvents) == 1 && lEvents[0] == "set:0=9", "list subscript store, got " + str(lEvents))
lEvents.clear()
l.pop()
assert(len(lEvents) == 1 && lEvents[0] == "pop:3=4", "list pop names the index and carries the element, got " +
        str(lEvents))
lEvents.clear()
l.pop(0)
assert(len(lEvents) == 1 && lEvents[0] == "pop:0=9", "list pop with an index names that index, got " + str(lEvents))
lEvents.clear()
l.insert(1, 7)
assert(len(lEvents) == 1 && lEvents[0] == "insert:1=7", "list insert, got " + str(lEvents))
lEvents.clear()
l.remove(7)
assert(len(lEvents) == 1 && lEvents[0] == "remove:7=7", "list remove carries the removed element, got " + str(lEvents))
lEvents.clear()
l.clear()
assert(len(lEvents) == 1 && lEvents[0] == "clear:void=void", "list clear removes several elements, got " + str(lEvents))

# ---- dict reads: one event per key read
rd = {"a": 1, "b": 2}
rdEvents = Recorder()
rd.observeRead(function(c, key) {
    rdEvents.append(str(key))
})
_ = rd["a"]
assert(len(rdEvents) == 1 && rdEvents[0] == "a", "dict subscript read, got " + str(rdEvents))
rdEvents.clear()
_ = rd.a
assert(len(rdEvents) == 1 && rdEvents[0] == "a", "dict dot read, got " + str(rdEvents))
rdEvents.clear()
_ = rd.get("b")
assert(len(rdEvents) == 1 && rdEvents[0] == "b", "dict get, got " + str(rdEvents))
rdEvents.clear()
_ = rd.get("zz")
assert(len(rdEvents) == 1 && rdEvents[0] == "zz", "dict get of a missing key still reads the key, got " +
        str(rdEvents))
rdEvents.clear()
_ = rd.contains("a")
assert(len(rdEvents) == 1 && rdEvents[0] == "a", "dict contains, got " + str(rdEvents))
rdEvents.clear()
_ = rd.has("a")
assert(len(rdEvents) == 1 && rdEvents[0] == "a", "dict has, got " + str(rdEvents))
rdEvents.clear()
_ = rd.keys()
assert(len(rdEvents) == 2 && rdEvents[0] == "a" && rdEvents[1] == "b", "dict keys, got " + str(rdEvents))
rdEvents.clear()
_ = rd.values()
assert(len(rdEvents) == 2 && rdEvents[0] == "a" && rdEvents[1] == "b", "dict values, got " + str(rdEvents))
rdEvents.clear()
_ = rd.items()
assert(len(rdEvents) == 2 && rdEvents[0] == "a" && rdEvents[1] == "b", "dict items, got " + str(rdEvents))
rdEvents.clear()
for k : rd {
    _ = k
}
assert(len(rdEvents) == 2 && rdEvents[0] == "a" && rdEvents[1] == "b", "dict for-in, got " + str(rdEvents))

# ---- list reads: one event per index read
rl = [10, 20, 30]
rlEvents = Recorder()
rl.observeRead(function(c, key) {
    rlEvents.append(str(key))
})
_ = rl[1]
assert(len(rlEvents) == 1 && rlEvents[0] == "1", "list subscript read, got " + str(rlEvents))
rlEvents.clear()
_ = rl.contains(30)
assert(len(rlEvents) == 3, "list contains reads up to the match, got " + str(rlEvents))
rlEvents.clear()
_ = rl.first()
assert(len(rlEvents) == 1 && rlEvents[0] == "0", "list first, got " + str(rlEvents))
rlEvents.clear()
_ = rl.last()
assert(len(rlEvents) == 1 && rlEvents[0] == "2", "list last, got " + str(rlEvents))
rlEvents.clear()
_ = rl.index(30)
assert(len(rlEvents) == 3, "list index reads up to the match, got " + str(rlEvents))
rlEvents.clear()
_ = rl.count(10)
assert(len(rlEvents) == 3, "list count reads every element, got " + str(rlEvents))
rlEvents.clear()
for x : rl {
    _ = x
}
assert(len(rlEvents) == 3, "list for-in, got " + str(rlEvents))
rlEvents.clear()
_ = rl.map(function(x) { return x })
assert(len(rlEvents) == 3, "list map, got " + str(rlEvents))
rlEvents.clear()
_ = rl.filter(function(x) { return x > 5 })
assert(len(rlEvents) == 3, "list filter, got " + str(rlEvents))
rlEvents.clear()
_ = rl.reduce(function(a, b) { return a + b }, 0)
assert(len(rlEvents) == 3, "list reduce, got " + str(rlEvents))
rlEvents.clear()
_ = rl.slice(0, 2)
assert(len(rlEvents) == 2 && rlEvents[0] == "0" && rlEvents[1] == "1", "list slice reads the sliced range, got " +
        str(rlEvents))
rlEvents.clear()
_ = rl.flatten()
assert(len(rlEvents) == 3, "list flatten, got " + str(rlEvents))
rlEvents.clear()
_ = rl.unique()
assert(len(rlEvents) == 3, "list unique, got " + str(rlEvents))
rlEvents.clear()
_ = rl.join(",")
assert(len(rlEvents) == 3, "list join, got " + str(rlEvents))
rlEvents.clear()
_ = rl.toString()
assert(len(rlEvents) == 3, "list toString, got " + str(rlEvents))

# ---- set read
rs = set(1, 2)
rsEvents = Recorder()
rs.observeRead(function(c, key) {
    rsEvents.append(str(key))
})
_ = rs.contains(1)
assert(len(rsEvents) == 1 && rsEvents[0] == "1", "set contains, got " + str(rsEvents))

# ---- len reads no element but fires the "#len" length event
rdEvents.clear()
rlEvents.clear()
rsEvents.clear()
_ = len(rd)
_ = len(rl)
_ = len(rs)
assert(len(rdEvents) == 1 && rdEvents[0] == "#len", "dict len fires the #len event, got " + str(rdEvents))
assert(len(rlEvents) == 1 && rlEvents[0] == "#len", "list len fires the #len event, got " + str(rlEvents))
assert(len(rsEvents) == 1 && rsEvents[0] == "#len", "set len fires the #len event, got " + str(rsEvents))
