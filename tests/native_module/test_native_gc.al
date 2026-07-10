# Test: native module GC and memory behavior
import testNativeMod

# 1. Native function returning object
obj = testNativeMod.make_object()
assert(obj.value == 42)

# 2. Native function returning list with elements
lst = testNativeMod.make_big_list(10)
assert(lst.len == 10)
assert(lst[0] == 0)
assert(lst[9] == 9)

# 3. Native function returning dict
d = testNativeMod.make_dict(3)
assert(d.len == 3)
assert(d["k0"] == 0)
assert(d["k2"] == 20)

# 4. Native function returning set
s = testNativeMod.make_set(5)
assert(s.len == 5)
assert(s.contains(0))
assert(s.contains(4))

# 5. Native string return under GC pressure
s = testNativeMod.make_big_string(100)
assert(s.len == 100)

# 6. Stress: create and discard many native objects (RC release must work)
for i : range(100) {
    o = testNativeMod.make_object()
    assert(o.value == 42)
}

# 7. Stress: create and discard many native lists
for i : range(100) {
    lst = testNativeMod.make_big_list(50)
    assert(lst.len == 50)
}

# 8. Stress: create and discard many native strings
for i : range(100) {
    s = testNativeMod.make_big_string(200)
    assert(s.len == 200)
}

# 9. Stress: create and discard many native dicts
for i : range(100) {
    d = testNativeMod.make_dict(10)
    assert(d.len == 10)
}

# 10. Stress: create and discard many native sets
for i : range(100) {
    s = testNativeMod.make_set(10)
    assert(s.len == 10)
}

<: "All native API GC tests passed"
