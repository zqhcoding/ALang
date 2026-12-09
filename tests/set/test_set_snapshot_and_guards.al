#!al
# Guard: set.toList() hands back a real snapshot, so mutating the set while
# walking the snapshot is safe (the walk sees only the frozen members and the
# set keeps every addition), set.pop() on an empty set raises IndexError under
# a typed catch, remove() of a missing member is a silent no-op that still
# returns the set itself for chaining, and the absent issubset,
# issuperset, and symmetric_difference_update methods raise AttributeError
# naming the method instead of being silently emulated.
failures = ""

# Arm 1: the toList() snapshot is frozen; set mutation during the walk is safe.
# Set order is hash-internal and platform-seeded, so the asserts compare as a
# set (same elements, no order or duplication claims).
s = {1, 2, 3}
snap = s.toList()
for x : snap {
    s.add(x * 10)
}
assert(snap.len == 3, "the snapshot must stay frozen during the walk")
snapHas = {1: false, 2: false, 3: false}
for x : snap {
    snapHas[x] = true
}
assert(snapHas[1] && snapHas[2] && snapHas[3],
    "the snapshot must not observe the additions; got: " + str(snap))
after = s.toList()
assert(after.len == 6, "the set must have taken all three additions; got len " + str(after.len))
assert(after.contains(10) && after.contains(20) && after.contains(30), "the added members must be present")

# Arm 2: set.pop() on an empty set raises IndexError with its message.
msg = ""
try {
    set().pop()
} catch e : IndexError {
    msg = str(e)
}
assert(msg != "", "popping an empty set must raise IndexError")
assert(msg.contains("set.pop() on empty set"), "the message must name the empty-pop site")

# Arm 3: remove() of a missing member is a silent no-op returning the set.
s2 = {1, 2, 3}
r = s2.remove(999)
assert(s2.len == 3, "a missing remove must not change the set")
assert(r == s2, "remove must return the set itself")

# Arm 4: absent set methods raise AttributeError naming the method.
raised = ""
s1 = {1}
s1b = {1, 2}
try {
    s1.issubset(s1b)
} catch e : AttributeError {
    raised = str(e)
}
assert(raised != "", "issubset must raise AttributeError")
assert(raised.contains("issubset"), "the message must name the method")

for name : ["issuperset", "symmetric_difference_update"] {
    raised = false
    try {
        s3 = {1}
        if name == "issuperset" {
            s3.issuperset({1})
        } else {
            s3.symmetric_difference_update({2})
        }
    } catch e : AttributeError {
        raised = true
    }
    assert(raised, name + " must raise AttributeError")
}

if failures != "" {
    assert(false, failures)
}
<: "test_set_snapshot_and_guards: PASS"
