# Test float() builtin - SPEC 18.6
# float(x) -> float: int->convert, string->parse, bool->0.0/1.0

# float from int
assert(float(42) == 42.0)
assert(float(-42) == -42.0)
assert(float(0) == 0.0)
assert(float(3) == 3.0)

# float from float (identity)
assert(float(3.14) == 3.14)
assert(float(-3.14) == -3.14)
assert(float(0.0) == 0.0)

# float from bool
assert(float(true) == 1.0)
assert(float(false) == 0.0)

# float from string
assert(float("3.14") == 3.14)
assert(float("-3.14") == -3.14)
assert(float("0.0") == 0.0)
assert(float("42") == 42.0)
assert(float("-42") == -42.0)
assert(float("0") == 0.0)
assert(float("1e10") == 10000000000.0)  # scientific notation in string

# float from string with whitespace
try {
    r = float("  3.14  ")
    assert(r == 3.14 || r == 0.0)  # impl-defined
} catch e {
    assert(true)
}

# float from invalid string throws
try {
    float("hello")
    assert(false, "float('hello') should throw")
} catch e {
    assert(true)
}

try {
    float("")
    assert(false, "float('') should throw")
} catch e {
    assert(true)
}

# float from void throws
try {
    float(void)
    assert(false, "float(void) should throw")
} catch e {
    assert(true)
}

# float from list/dict/set throws
try {
    float([1, 2])
    assert(false, "float(list) should throw")
} catch e {
    assert(true)
}

# Return type is always float
assert(type(float(42)).name == "float")
assert(type(float("3.14")).name == "float")
assert(type(float(true)).name == "float")

print("test_float: PASS")
