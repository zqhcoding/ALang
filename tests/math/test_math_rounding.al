# Test math.ceil/floor/round/trunc/fabs - SPEC 12.3.4
import math

# ceil
assert(type(math.ceil(3.2)).name == "float")
assert(math.ceil(3.2) == 4.0)
assert(math.ceil(3.0) == 3.0)
assert(math.ceil(-3.2) == -3.0)
assert(math.ceil(-3.0) == -3.0)
assert(math.ceil(0.1) == 1.0)
assert(math.ceil(-0.1) == 0.0)

# floor
assert(type(math.floor(3.8)).name == "float")
assert(math.floor(3.8) == 3.0)
assert(math.floor(3.0) == 3.0)
assert(math.floor(-3.8) == -4.0)
assert(math.floor(-3.0) == -3.0)
assert(math.floor(0.1) == 0.0)
assert(math.floor(-0.1) == -1.0)

# round
assert(type(math.round(3.5)).name == "float")
assert(math.round(3.5) == 4.0)
assert(math.round(3.4) == 3.0)
assert(math.round(3.6) == 4.0)
assert(math.round(-3.5) == -4.0)
assert(math.round(-3.4) == -3.0)
assert(math.round(-3.6) == -4.0)
assert(math.round(0.5) == 1.0)
assert(math.round(-0.5) == -1.0)

# trunc (truncates toward zero)
assert(type(math.trunc(3.8)).name == "float")
assert(math.trunc(3.8) == 3.0)
assert(math.trunc(3.0) == 3.0)
assert(math.trunc(-3.8) == -3.0)
assert(math.trunc(-3.0) == -3.0)
assert(math.trunc(0.5) == 0.0)
assert(math.trunc(-0.5) == 0.0)

# fabs
assert(type(math.fabs(-5.0)).name == "float")
assert(math.fabs(-5.0) == 5.0)
assert(math.fabs(5.0) == 5.0)
assert(math.fabs(0.0) == 0.0)
assert(math.fabs(-0.0) == 0.0)
assert(math.fabs(3.14) == 3.14)
assert(math.fabs(-3.14) == 3.14)

# Accepts int args (returns float)
assert(math.ceil(3) == 3.0)
assert(math.floor(3) == 3.0)
assert(math.round(3) == 3.0)
assert(math.trunc(3) == 3.0)
assert(math.fabs(5) == 5.0)

# Negative int args
assert(math.ceil(-3) == -3.0)
assert(math.floor(-3) == -3.0)
assert(math.fabs(-5) == 5.0)

print("test_math_rounding: PASS")
