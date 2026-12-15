#!al
# Trackable containers: the write event carries the replaced value as its
# fifth argument, and a dict write names the operation "add" when the key is
# new and "set" when it replaces an entry. Structural operations (append,
# insert, pop, remove, clear, sort, reverse) carry void as the old value. A
# set add of an element that is already a member changes nothing and raises
# no event.

failCount = {"n": 0}
function Check(name, cond) {
    if !cond {
        failCount["n"] = failCount["n"] + 1
        print("FAIL: " + name)
    }
}

# ---- dict subscript store: add vs set, and the replaced value
d = {"a": 1}
dEvents = []
d.observeWrite(function(c, op, key, nv, old) {
    dEvents.append(op + ":" + str(key) + "=" + str(nv) + "/" + str(old))
})
d["a"] = 2
Check("dict overwrite of an existing key is set", dEvents.len == 1 && dEvents[0] == "set:a=2/1")
dEvents.clear()
d["b"] = 3
Check("dict insert of a new key is add", dEvents.len == 1 && dEvents[0] == "add:b=3/void")
dEvents.clear()
d["a"] = 2
Check("a same-value overwrite still fires set with the old value",
      dEvents.len == 1 && dEvents[0] == "set:a=2/2")
dEvents.clear()
d["void-key"] = void
Check("storing void into a new key is add with a void old value",
      dEvents.len == 1 && dEvents[0] == "add:void-key=void/void")
dEvents.clear()
d["void-key"] = 1
Check("overwriting a void-valued key is set", dEvents.len == 1 && dEvents[0] == "set:void-key=1/void")
dEvents.clear()

# ---- dict dot store: same contract as the subscript form
d.b = 4
Check("dot store on an existing key is set", dEvents.len == 1 && dEvents[0] == "set:b=4/3")
dEvents.clear()
d.c = 5
Check("dot store on a new key is add", dEvents.len == 1 && dEvents[0] == "add:c=5/void")
dEvents.clear()

# ---- dict put: same contract as the subscript form
d.put("c", 6)
Check("put on an existing key is set", dEvents.len == 1 && dEvents[0] == "set:c=6/5")
dEvents.clear()
d.put("e", 7)
Check("put on a new key is add", dEvents.len == 1 && dEvents[0] == "add:e=7/void")
dEvents.clear()

# ---- dict merge: one event per entry, named by key existence
d.merge({"c": 8, "f": 9})
Check("merge names an existing key set and a new key add",
      dEvents.len == 2 && dEvents[0] == "set:c=8/6" && dEvents[1] == "add:f=9/void")
dEvents.clear()

# ---- the old value stays usable inside the callback
oldSeen = {"val": void}
holder = {"obj": {"tag": "first"}}
holder.observeWrite(function(c, op, key, nv, old) {
    if old != void {
        oldSeen["val"] = old["tag"]
    }
})
holder["obj"] = {"tag": "second"}
Check("the old value is the replaced object, not a copy of the new one",
      oldSeen["val"] == "first")

# ---- list subscript store: the replaced element, and a gap fill
l = [1, 2, 3]
lEvents = []
l.observeWrite(function(c, op, key, nv, old) {
    lEvents.append(op + ":" + str(key) + "=" + str(nv) + "/" + str(old))
})
l[1] = 20
Check("list subscript store carries the replaced element",
      lEvents.len == 1 && lEvents[0] == "set:1=20/2")
lEvents.clear()
l[5] = 6
Check("a gap fill has no previous element",
      lEvents.len == 1 && lEvents[0] == "set:5=6/void" && l[3] == 0 && l[4] == 0)
lEvents.clear()

# ---- structural list operations carry void as the old value
l2 = [1]
l2Events = []
l2.observeWrite(function(c, op, key, nv, old) {
    l2Events.append(op + ":" + str(key) + "=" + str(nv) + "/" + str(old))
})
l2.append(2)
l2.insert(0, 9)
l2.pop()
l2.remove(9)
l2.sort()
l2.reverse()
l2.clear()
Check("structural list operations carry a void old value",
      l2Events.len == 7 && l2Events[0] == "append:1=2/void" && l2Events[1] == "insert:0=9/void" &&
      l2Events[2] == "pop:2=2/void" && l2Events[3] == "remove:9=9/void" && l2Events[4] == "sort:void=void/void" &&
      l2Events[5] == "reverse:void=void/void" && l2Events[6] == "clear:void=void/void")

# ---- a tracked child list may stay in integer storage; its store still
#      carries the replaced element
parent = {"l": [1, 2]}
parentEvents = []
parent.observeWrite(function(c, op, key, nv, old) {
    parentEvents.append(op + ":" + str(key) + "=" + str(nv) + "/" + str(old))
})
child = parent["l"]
child.append(3)
child[0] = 10
Check("an integer-storage child list reports the replaced element",
      parentEvents.len == 2 && parentEvents[0] == "append:2=3/void" && parentEvents[1] == "set:0=10/1")

# ---- set: an add of an existing member raises no event
s = set(1, 2)
sEvents = []
s.observeWrite(function(c, op, key, nv, old) {
    sEvents.append(op + ":" + str(key) + "/" + str(old))
})
s.add(3)
Check("set add of a new element is add", sEvents.len == 1 && sEvents[0] == "add:3/void")
sEvents.clear()
s.add(3)
Check("a repeated set add raises no event", sEvents.len == 0)
sEvents.clear()
s.remove(1)
s.pop()
s.clear()
Check("set removals carry a void old value",
      sEvents.len == 3 && sEvents[0] == "remove:1/void" && sEvents[2] == "clear:void/void")

# ---- a callback with fewer parameters still works (trailing args dropped)
few = {"k": 1}
fewEvents = []
few.observeWrite(function(c, op, key, nv) {
    fewEvents.append(op + ":" + str(key) + "=" + str(nv))
})
few["k"] = 2
few["j"] = 3
Check("a four-parameter callback receives the same events",
      fewEvents.len == 2 && fewEvents[0] == "set:k=2" && fewEvents[1] == "add:j=3")

if failCount["n"] == 0 {
    print("container write events with old value: PASS")
} else {
    print("container write events with old value: " + str(failCount["n"]) + " failures")
    assert(false)
}
