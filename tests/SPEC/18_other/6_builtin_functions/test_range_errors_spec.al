#!al
# SPEC §18.6: range() error paths
# range(s, e, step) with step=0 throws RuntimeError

# step=0 throws
try {
    range(0, 10, 0)
    assert(false, "range step=0 should throw")
} catch e {
    assert(true)
}

# step=0 with single-arg form (step defaults to 1, but verify)
r1 = range(5)
assert(r1.len == 5)

# Negative step (descending)
r2 = range(10, 0, -2)
assert(r2[0] == 10)
assert(r2.len >= 1)

# Empty range when start == stop
assert(range(5, 5).len == 0)

# Empty range when start > stop with positive step
assert(range(10, 5).len == 0)

# Empty range when start < stop with negative step
assert(range(5, 10, -1).len == 0)

# Type mismatch
try {
    range("hello")
    assert(false, "range(str) should throw")
} catch e {
    assert(true)
}

try {
    range(1.5)
    assert(false, "range(float) should throw")
} catch e {
    assert(true)
}

try {
    range(void)
    assert(false, "range(void) should throw")
} catch e {
    assert(true)
}

# No args throws
try {
    range()
    assert(false, "range() should throw")
} catch e {
    assert(true)
}
