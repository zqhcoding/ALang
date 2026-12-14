#!al
# Trackable containers: a subscript read raises its event after the read
# result is in place, and it keeps the container alive until the callback
# returns. A container whose only reference was the operand stack is
# therefore still valid inside the callback, also when the callback
# allocates enough to start a collection.

seen = []

function MakeDict() {
    d = {"k": 41}
    d.observeRead(function(c, key) {
        junk = []
        for i : range(200) {
            junk.append({"i": i})
        }
        seen.append(str(key) + "=" + type(c).name)
    })
    return d
}

function MakeList() {
    l = [7]
    l.observeRead(function(c, key) {
        junk = []
        for i : range(200) {
            junk.append([i])
        }
        seen.append(str(key) + "=" + type(c).name)
    })
    return l
}

# The temporary dict is referenced only by the operand stack when the read
# event fires.
value = MakeDict()["k"]
assert(value == 41, "the subscript read of a temporary dict returns the element, got " + str(value))
assert(len(seen) == 1 && seen[0] == "k=dict", "the callback saw the live temporary dict, got " + str(seen))

seen.clear()
value = MakeDict().k
assert(value == 41, "the dot read of a temporary dict returns the element, got " + str(value))
assert(len(seen) == 1 && seen[0] == "k=dict", "the callback saw the live temporary dict, got " + str(seen))

seen.clear()
value = MakeList()[0]
assert(value == 7, "the subscript read of a temporary list returns the element, got " + str(value))
assert(len(seen) == 1 && seen[0] == "0=list", "the callback saw the live temporary list, got " + str(seen))
