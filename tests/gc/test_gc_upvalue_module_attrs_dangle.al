# Closure bindings that reach module state must stay stable. Two guard
# layers:
#
# 1. A class defined inside a function captures the enclosing function's
#    local at class-definition time (the compile-time capture source): the
#    binding reads and extern-writes that local, and a same-name module
#    attribute set from outside is a separate, unrelated binding.
#
# 2. A method reading a name that has NO compiled binding anywhere resolves
#    through the module tier on every access - a live view of the module
#    attribute. Writes round-trip, and rehash storms that move the
#    attribute's storage never strand the read on stale memory: no captured
#    storage pointer exists for this shape (the historical bug family this
#    file guards against - an open upvalue aliasing a FlatHashMap bucket
#    array that a later insert freed - is unreachable because tier reads
#    re-resolve instead of capturing).
import upvalue_attrmod

# Grow the module attrs past the rehash boundaries first, so any capture
# that DID alias bucket storage would point into a malloc-backed array that
# later growth frees back to malloc.
for i : range(600) {
    setattr(upvalue_attrmod, "padA" + str(i), i)
}

upvalue_attrmod.x = 100

# ---- 1. Compile-time capture: the enclosing local wins ----
P = upvalue_attrmod.makeProbe()
p = P()

# The closure binding observes the local's value present at definition time,
# not the module attribute of the same name (100).
assert(p.get() == 1, %"captured local reads 1, got {p.get()}")

# The extern write in the setter targets the same captured binding: the
# round-trip stays inside the closure's shared upvalue.
p.set(7)
assert(p.get() == 7, %"set round-trips through the captured binding, got {p.get()}")
assert(upvalue_attrmod.x == 100, "the module attribute is untouched by the captured binding")

# ---- 2. Module-tier live view: no compiled binding anywhere ----
upvalue_attrmod.attrName = 100
A = upvalue_attrmod.makeAttrProbe()
a = A()
assert(a.get() == 100, %"tier read observes the attribute, got {a.get()}")
a.set(7)
assert(a.get() == 7, %"tier write round-trips, got {a.get()}")

# Rehash storm: enough unique dynamic attributes to force repeated bucket
# growth; both guard shapes must read the same values afterwards.
for i : range(1200) {
    setattr(upvalue_attrmod, "padB" + str(i), i)
}

assert(p.get() == 7, %"captured binding stable across rehashes, got {p.get()}")
assert(a.get() == 7, %"tier read stable across rehashes, got {a.get()}")
a.set(9)
assert(a.get() == 9, %"tier write lands on live storage, got {a.get()}")
assert(upvalue_attrmod.attrName == 9, "the attribute itself holds the tier write")

print("PASS")
