# Test: advanced native module GC and memory scenarios
# Covers: linked objects, return-as-is, temp objects, nested calls,
# coroutine yield path, RC stress, cross-boundary cycles.
import testNativeMod

_GC_LOW = 500

# ============================================================
# 1. Return arg object as-is (defensive pointer-comparison test)
# ============================================================
# Tests the edge case where a native function returns an arg object
# without going through ApiMakeObject. The VM must detect this via
# pointer comparison and NOT over-GcUnref the LangSlot.
obj1 = testNativeMod.make_object()
assert(obj1.value == 42)
# Call return_arg_as_object with the same object
same = testNativeMod.return_arg_as_object(obj1)
assert(same.value == 42)  # Must still be accessible (no use-after-free)

# ============================================================
# 2. Linked object: create new object referencing an arg
# ============================================================
obj2 = testNativeMod.make_object()
assert(obj2.value == 42)
linked = testNativeMod.make_linked_obj(obj2)
assert(linked.value == 99)       # New object's own attr
assert(linked.ref.value == 42)   # References the arg's attr
# Verify the arg is still alive after linked goes out of scope
obj3 = testNativeMod.make_object()
linked2 = testNativeMod.make_linked_obj(obj3)
assert(linked2.ref.value == 42)

# ============================================================
# 3. Temp objects created internally (GC sweep recovery test)
# ============================================================
count = testNativeMod.make_temp_objs(50)
assert(count == 50)

# ============================================================
# 4. Nested native calls creating objects
# ============================================================
# Call make_linked_obj with the result of make_object
obj4 = testNativeMod.make_linked_obj(testNativeMod.make_object())
assert(obj4.value == 99)
assert(obj4.ref.value == 42)

# ============================================================
# 5. Stress: rapid create/discard linked objects (RC release)
# ============================================================
for i : range(200) {
    base = testNativeMod.make_object()
    linked = testNativeMod.make_linked_obj(base)
    assert(linked.ref.value == 42)
}

# ============================================================
# 6. Stress: return_arg_as_object in a loop (defensive path)
# ============================================================
for i : range(200) {
    o = testNativeMod.make_object()
    same = testNativeMod.return_arg_as_object(o)
    assert(same.value == 42)
}

# ============================================================
# 7. Mixed: return_arg creating new objects from object args
# ============================================================
for i : range(200) {
    o = testNativeMod.make_object()
    cloned = testNativeMod.return_arg(1, o)
    assert(cloned.value == 42)
}

# ============================================================
# 8. Temp objects stress (GC sweep must recover leaked GcRefs)
# ============================================================
for i : range(100) {
    n = testNativeMod.make_temp_objs(100)
    assert(n == 100)
}

# ============================================================
# 9. Coroutine interleaved with native object creation
# Tests that InstDoCall yield path doesn't leak, and that
# after coroutine resume, native object creation still works.
# ============================================================
function nativeInCoro() {
    # Create native object inside coroutine
    cobj = testNativeMod.make_object()
    assert(cobj.value == 42)
    # Create linked object
    clinked = testNativeMod.make_linked_obj(cobj)
    assert(clinked.ref.value == 42)
    # Return arg as-is inside coroutine
    csame = testNativeMod.return_arg_as_object(cobj)
    assert(csame.value == 42)
}

c = co nativeInCoro()
c.result  # Wait for completion

# ============================================================
# 10. Mixed scenario: A-Lang cycle with native-created objects
# ============================================================
class Wrapper {
    val = void
    next = void
}

function BuildCycle(count) {
    first = testNativeMod.make_object()
    prev = Wrapper()
    prev.val = first
    root = prev
    for i : range(count) {
        cur = Wrapper()
        cur.val = testNativeMod.make_object()
        prev.next = cur
        prev = cur
    }
    prev.next = root  # Close the cycle
    return root
}

# Create and discard cycles to ensure GC doesn't crash
for i : range(50) {
    cycle = BuildCycle(10)
    assert(cycle.val.value == 42)
}

# ============================================================
# 11. Return_arg_as_object called with wrong arg type
# ============================================================
voidResult = testNativeMod.return_arg_as_object(42)
assert(voidResult == void)

<: "All advanced native GC tests passed"
