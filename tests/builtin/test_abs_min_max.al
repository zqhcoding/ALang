# Test abs(), min(), max() builtins - SPEC 18.6
# abs(x) -> int|float: absolute value
# min(a, b) -> int|float: minimum of two
# max(a, b) -> int|float: maximum of two

# --- abs ---

# abs of int
assert(abs(5) == 5)
assert(abs(-5) == 5)
assert(abs(0) == 0)
assert(type(abs(5)).name == "int")
assert(type(abs(-5)).name == "int")

# abs of float
assert(abs(3.14) == 3.14)
assert(abs(-3.14) == 3.14)
assert(abs(0.0) == 0.0)
assert(type(abs(3.14)).name == "float")
assert(type(abs(-3.14)).name == "float")

# abs of negative float
assert(abs(-0.5) == 0.5)

# abs of large numbers
assert(abs(1000000) == 1000000)
assert(abs(-1000000) == 1000000)

# abs type mismatch: non-numeric
try {
    abs("hello")
    assert(false, "abs(str) should throw")
} catch e {
    assert(true)
}

try {
    abs(void)
    assert(false, "abs(void) should throw")
} catch e {
    assert(true)
}

try {
    abs([1, 2])
    assert(false, "abs(list) should throw")
} catch e {
    assert(true)
}

# abs with no args throws
try {
    abs()
    assert(false, "abs() should throw")
} catch e {
    assert(true)
}

# --- min ---

# min of two ints returns int
assert(min(3, 7) == 3)
assert(min(7, 3) == 3)
assert(min(-5, 5) == -5)
assert(min(0, 0) == 0)
assert(type(min(3, 7)).name == "int")

# min of two floats returns float
assert(min(3.5, 7.5) == 3.5)
assert(min(7.5, 3.5) == 3.5)
assert(type(min(3.5, 7.5)).name == "float")

# min of mixed int/float returns float
r1 = min(3, 7.5)
assert(r1 == 3.0)
assert(type(r1).name == "float")

r2 = min(7.5, 3)
assert(r2 == 3.0)
assert(type(r2).name == "float")

# min with equal values
assert(min(5, 5) == 5)
assert(min(5.0, 5.0) == 5.0)

# --- max ---

# max of two ints returns int
assert(max(3, 7) == 7)
assert(max(7, 3) == 7)
assert(max(-5, 5) == 5)
assert(max(0, 0) == 0)
assert(type(max(3, 7)).name == "int")

# max of two floats returns float
assert(max(3.5, 7.5) == 7.5)
assert(max(7.5, 3.5) == 7.5)
assert(type(max(3.5, 7.5)).name == "float")

# max of mixed int/float returns float
r3 = max(3, 7.5)
assert(r3 == 7.5)
assert(type(r3).name == "float")

r4 = max(7.5, 3)
assert(r4 == 7.5)
assert(type(r4).name == "float")

# max with equal values
assert(max(5, 5) == 5)
assert(max(5.0, 5.0) == 5.0)

# --- min/max error paths ---

# Wrong arg count
try {
    min(3)
    assert(false, "min(1 arg) should throw")
} catch e {
    assert(true)
}

try {
    max(3)
    assert(false, "max(1 arg) should throw")
} catch e {
    assert(true)
}

try {
    min()
    assert(false, "min() should throw")
} catch e {
    assert(true)
}

try {
    max()
    assert(false, "max() should throw")
} catch e {
    assert(true)
}

# Type mismatch
try {
    min("a", "b")
    assert(false, "min(str, str) should throw")
} catch e {
    assert(true)
}

try {
    max(void, void)
    assert(false, "max(void, void) should throw")
} catch e {
    assert(true)
}

print("test_abs_min_max: PASS")
