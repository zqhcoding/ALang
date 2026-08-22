# Test math.min, math.max, math.random - SPEC 12.3.4
import math

# min with two ints returns int
r1 = math.min(3, 7)
assert(r1 == 3)
assert(type(r1).name == "int")

# min with two floats returns float
r2 = math.min(3.5, 7.5)
assert(r2 == 3.5)
assert(type(r2).name == "float")

# min with mixed int/float returns float
r3 = math.min(3, 7.5)
assert(r3 == 3.0)
assert(type(r3).name == "float")

# min with negative values
assert(math.min(-3, -7) == -7)
assert(math.min(-3.5, -7.5) == -7.5)
assert(math.min(0, -1) == -1)
assert(math.min(-1, 0) == -1)

# min with equal values
assert(math.min(5, 5) == 5)
assert(math.min(5.0, 5.0) == 5.0)

# max with two ints returns int
r4 = math.max(3, 7)
assert(r4 == 7)
assert(type(r4).name == "int")

# max with two floats returns float
r5 = math.max(3.5, 7.5)
assert(r5 == 7.5)
assert(type(r5).name == "float")

# max with mixed int/float returns float
r6 = math.max(3, 7.5)
assert(r6 == 7.5)
assert(type(r6).name == "float")

# max with negative values
assert(math.max(-3, -7) == -3)
assert(math.max(-3.5, -7.5) == -3.5)
assert(math.max(0, -1) == 0)
assert(math.max(-1, 0) == 0)

# max with equal values
assert(math.max(5, 5) == 5)
assert(math.max(5.0, 5.0) == 5.0)

# --- random ---

# random() returns float in [0, 1)
v = math.random()
assert(type(v).name == "float")
assert(v >= 0.0)
assert(v < 1.0)

# Multiple calls produce different values (extremely unlikely to be equal)
v2 = math.random()
v3 = math.random()
v4 = math.random()
# At least one of the three should differ from v
assert(v2 != v || v3 != v || v4 != v)

# All values still in [0, 1)
assert(v2 >= 0.0)
assert(v2 < 1.0)
assert(v3 >= 0.0)
assert(v3 < 1.0)
assert(v4 >= 0.0)
assert(v4 < 1.0)

# random() accepts no args; ignores extra args (still returns float in [0, 1))
r7 = math.random(42)
assert(type(r7).name == "float")
assert(r7 >= 0.0)
assert(r7 < 1.0)

print("test_math_min_max_random: PASS")
