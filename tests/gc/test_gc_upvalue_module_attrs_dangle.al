# Open upvalues captured from module-namespace attrs must not dangle across
# attrs rehashes. When a class defined inside a function is instantiated after
# the defining function returned, closure capture for a free variable falls
# back to FindLoadedName, which can return a Slot* INSIDE the module object's
# FlatHashMap bucket storage (a dynamic module attribute set from outside).
# Any later insert that grows the map frees the old bucket array (SlabAlloc:
# back to the slab pool; arrays larger than 8KB go back to malloc), and the
# open upvalue's stackPtr then points into freed memory:
#   - reads return <invalid> garbage (release) or heap-use-after-free (ASan,
#     InstLoadUpvalue vm.cc:20843)
#   - writes corrupt the freed region with an attacker-controlled Slot value
#     (ASan: heap-use-after-free WRITE in InstStoreUpvalue vm.cc:20856) - the
#     slab-resident variant of this write is the delayed wild-pointer crash
#     family seen downstream (freelist/cache-pop corruption).
import upvalue_attrmod

# Grow the module attrs past the 1024-bucket boundary first, so the bucket
# array that gets captured into is malloc-backed and a later rehash frees it
# back to malloc (deterministic ASan visibility).
for i : range(600) {
    setattr(upvalue_attrmod, "padA" + str(i), i)
}

upvalue_attrmod.x = 100

P = upvalue_attrmod.makeProbe()
p = P()

# Capture witness: the closure binding observes the attribute value present
# at instantiation time, and set/get round-trip through the same binding.
assert(p.get() == 100)
p.set(7)
assert(p.get() == 7)

# Rehash storm: enough unique dynamic attributes to force repeated growth;
# every growth frees the previous bucket array the upvalue still points into.
for i : range(1200) {
    setattr(upvalue_attrmod, "padB" + str(i), i)
}

# The captured binding must survive the rehash without reading freed memory:
# whether the fix keeps a stable cell or re-resolves the live attribute, the
# value observed here must stay 7 (today it reads <invalid> from the freed
# array; under ASan the read aborts with heap-use-after-free).
assert(p.get() == 7)

# The write side is the wild-writer: it must land on live storage (stable
# cell or live attribute), never on the freed bucket array.
p.set(9)
assert(p.get() == 9)

print("PASS")
