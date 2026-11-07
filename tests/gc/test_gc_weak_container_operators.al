#!al
# TODO: mismatch - RED guard for an open defect: SPEC 15.5 says weak
# containers read/write with the same operator surface as the strong
# dict/set (its own example does d["cache"] = big), but the subscript
# read/write paths and the direct for-in form on WeakSet reject weak
# containers with TypeError. Turns green when the operator paths are
# wired to the weak-container bridge.

class T { v = 0 }

# --- subscript write on the weak dict family (SPEC 15.5 example shape) ---
big = T()
d = WeakValueDict()
d["cache"] = big
assert(len(d) == 1, "weakvaluedict subscript write stores")

# --- subscript read on the weak dict family ---
k = T()
kd = WeakKeyDict()
kd.put(k, "v1")
assert(kd[k] == "v1", "weakkeydict subscript read resolves")

# --- direct for-in over a WeakSet (SPEC: iter() snapshots live entries) ---
s = WeakSet()
m1 = T()
m2 = T()
s.add(m1)
s.add(m2)
n = 0
for x : s {
    n += 1
}
assert(n == 2, "weakset for-in visits live members")

# --- the method-call half that already works (keep green) ---
assert(kd.get(k) == "v1", "weakkeydict method get works")
assert(len(kd) == 1, "weakkeydict len works")
assert(len(s) == 2, "weakset len works")
assert(iter(s) != void, "weakset iter() works")

print("PASS weak container operator surface")
