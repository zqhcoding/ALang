#!al
# Trackable containers: observeWrite/observeRead fire on the main mutation
# and read paths; deep state tracking propagates the parent's observers to
# child containers lazily.

failCount = {"n": 0}

function Check(name, cond) {
    if !cond {
        failCount["n"] = failCount["n"] + 1
        print("FAIL: " + name)
    }
}

# write observation: subscript store + dot-sugar store + put + method mutations
state = {"count": 0, "items": []}
writes = []
state.observeWrite(function(c, op, key, nv) {
    writes.append(op + ":" + str(key))
})
state["count"] = 5
state.count = 7
state.put("extra", 9)
state["items"].append(1)
Check("subscript store observed", writes.len >= 1 && writes[0] == "set:count")
Check("dot sugar observed", writes.len >= 2 && writes[1] == "set:count")
Check("put observed", writes.len >= 3 && writes[2] == "put:extra")

# read observation
reads = []
state.observeRead(function(c, key) {
    reads.append(str(key))
})
_ = state["count"]
Check("read observed", reads.len >= 1 && reads[0] == "count")

# deep tracking: reading a child container out of a tracked parent attaches
# the parent's observers to the child; child mutations are observed
deepEvents = []
root = {"list": [1]}
root.observeWrite(function(c, op, key, nv) {
    deepEvents.append("root:" + op)
})
child = root["list"]
child.append(2)
Check("deep write observed", deepEvents.len >= 1)

# set observation
s = set(1)
sEvents = []
s.observeWrite(function(c, op, key, nv) {
    sEvents.append(op + ":" + str(key))
})
s.add(5)
Check("set add observed", sEvents.len == 1 && sEvents[0] == "add:5")

# list mutations
l = [1, 2, 3]
lEvents = []
l.observeWrite(function(c, op, key, nv) {
    lEvents.append(op)
})
l.append(4)
l.pop()
l.insert(0, 9)
l.remove(2)
Check("list mutations observed", lEvents.len == 4 && lEvents[0] == "append" && lEvents[1] == "pop")

# clearing: void fn removes the observer; every later mutation and read is
# silent (zero events, not just no crash).
cleared = {"k": 1}
clearEvents = []
cleared.observeWrite(function(c, op, key, nv) {
    clearEvents.append(op + ":" + str(key))
})
cleared.observeWrite(void)
cleared["k"] = 2
_ = cleared["k"]
cleared.put("z", 9)
cleared.pop("k")
cleared.remove("z")
cleared.clear()
Check("cleared observer silent", clearEvents.len == 0)

# removal events: pop/remove/clear/merge fire with the documented payload
rmEvents = []
rm = {"a": 1, "b": 2, "c": 3}
rm.observeWrite(function(c, op, key, nv) {
    rmEvents.append(op + ":" + str(key))
})
rm.pop("a")
rm.remove("b")
rm.put("d", 4)
rm.merge({"e": 5})
Check("dict pop observed", rmEvents[0] == "pop:a")
Check("dict remove observed", rmEvents[1] == "remove:b")
Check("dict put observed", rmEvents[2] == "put:d")
Check("dict merge observed", rmEvents[3] == "merge:e")

setRmEvents = []
sr = set(1)
sr.observeWrite(function(c, op, key, nv) {
    setRmEvents.append(op + ":" + str(key))
})
sr.add(2)
sr.remove(1)
sr.pop()
Check("set add observed", setRmEvents[0] == "add:2")
Check("set remove observed", setRmEvents[1] == "remove:1")
Check("set pop observed", setRmEvents.len == 3)

# read events: get/contains/keys/items and the subscript/dot reads
readKeys = []
rd = {"x": 1, "y": 2}
rd.observeRead(function(c, key) {
    readKeys.append(str(key))
})
_ = rd.get("x")
_ = rd.contains("y")
_ = rd["x"]
_ = rd.x
_ = rd.keys()
Check("dict read events", readKeys.len == 6 && readKeys[0] == "x" && readKeys[1] == "y" && readKeys[4] == "x")

listReads = []
rl = [10, 20, 30]
rl.observeRead(function(c, key) {
    listReads.append(key)
})
_ = rl[1]
_ = rl.first()
_ = rl.contains(30)
_ = rl.index(20)
Check("list read events", listReads.len == 1 + 1 + 3 + 2 && listReads[0] == 1)

# reentrancy: mutating the observed container inside its own write callback
# is rejected with a RuntimeError
reentryBlocked = false
re = {"n": 0}
re.observeWrite(function(c, op, key, nv) {
    re["n"] = re["n"] + 1
})
try {
    re["n"] = 5
} catch err {
    reentryBlocked = true
}
Check("reentrant write rejected", reentryBlocked)

# deep tracking still propagates after the rework
deepEvents2 = []
root2 = {"list": [1]}
root2.observeWrite(function(c, op, key, nv) {
    deepEvents2.append("root:" + op)
})
child2 = root2["list"]
child2.append(2)
Check("deep write observed", deepEvents2.len >= 1)

# JIT equivalence is covered by the jit category (tracked containers abort
# recording; untracked containers keep the compiled-trace coverage).

if failCount["n"] == 0 {
    print("trackable containers: PASS")
} else {
    print("trackable containers: " + str(failCount["n"]) + " failures")
    assert(false)
}
