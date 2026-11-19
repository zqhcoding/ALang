#!al
# RED guard: augmented assignment on subscript targets.
# Compound assignment defines += -= *= /= %= &= |= ^= <<= >>= ; the subscript
# form expands "x += 5" as "x = x + 5" with no exclusion for subscript targets,
# and the element-assignment contract defines assignment via subscript. The compiler's
# aug-assign path only handles Name and Attribute targets, so the
# computed value is discarded and nothing is stored.

# List element aug-assign
a = [1, 2, 3]
a[0] += 5
assert(a[0] == 6, "a[0] += 5 must store 6, got " + str(a[0]))
assert(a.len == 3)

# Variable-index element aug-assign
i = 1
a[i] *= 10
assert(a[1] == 20, "a[1] *= 10 must store 20, got " + str(a[1]))

# Dict value aug-assign
d = {"x": 1}
d["x"] += 2
assert(d["x"] == 3, "d['x'] += 2 must store 3, got " + str(d["x"]))

k = "x"
d[k] *= 4
assert(d[k] == 12, "d[k] *= 4 must store 12, got " + str(d[k]))

<: "augassign-subscript OK"
