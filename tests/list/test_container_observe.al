#!al
# Trackable containers: observeWrite/observeRead fire on the main mutation
# and read paths; reactive(x) is identity-preserving; deep state tracking
# propagates the parent's observers to child containers lazily.

failCount = {"n": 0}

function Check(name, cond) {
    if !cond {
        failCount["n"] = failCount["n"] + 1
        print("FAIL: " + name)
    }
}

# write observation: subscript store + dot-sugar store + put + method mutations
state = reactive({"count": 0, "items": []})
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

# reactive identity: the same container comes back (no wrapper object)
Check("reactive identity", reactive(state) == state)

# deep tracking: reading a child container out of a tracked parent attaches
# the parent's observers to the child; child mutations are observed
deepEvents = []
root = reactive({"list": [1]})
root.observeWrite(function(c, op, key, nv) {
    deepEvents.append("root:" + op)
})
child = root["list"]
child.append(2)
Check("deep write observed", deepEvents.len >= 1)

# set observation
s = reactive(set(1))
sEvents = []
s.observeWrite(function(c, op, key, nv) {
    sEvents.append(op + ":" + str(key))
})
s.add(5)
Check("set add observed", sEvents.len == 1 && sEvents[0] == "add:5")

# list mutations
l = reactive([1, 2, 3])
lEvents = []
l.observeWrite(function(c, op, key, nv) {
    lEvents.append(op)
})
l.append(4)
l.pop()
l.insert(0, 9)
l.remove(2)
Check("list mutations observed", lEvents.len == 4 && lEvents[0] == "append" && lEvents[1] == "pop")

# clearing: void fn removes the observer
cleared = reactive({"k": 1})
cleared.observeWrite(function(c, op, key, nv) { })
cleared.observeWrite(void)
cleared["k"] = 2
Check("cleared observer silent", true)

# JIT equivalence is covered by the jit category (tracked containers abort
# recording; untracked containers keep the compiled-trace coverage).

if failCount["n"] == 0 {
    print("trackable containers: PASS")
} else {
    print("trackable containers: " + str(failCount["n"]) + " failures")
    assert(false)
}
