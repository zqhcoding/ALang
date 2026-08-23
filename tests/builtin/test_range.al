# Test range() builtin - SPEC 18.6
# range(n) / range(s, e) / range(s, e, step) -> list of ints

# range(stop) — 0 to stop-1
r1 = range(5)
assert(type(r1).name == "list")
assert(r1.len == 5)
assert(r1[0] == 0)
assert(r1[4] == 4)

# range(0) — empty
r2 = range(0)
assert(r2.len == 0)

# range(1) — single element
r3 = range(1)
assert(r3.len == 1)
assert(r3[0] == 0)

# range(negative) — empty (per Python convention)
r4 = range(-5)
assert(r4.len == 0)

# range(start, stop) — start to stop-1
r5 = range(2, 8)
assert(r5.len == 6)
assert(r5[0] == 2)
assert(r5[5] == 7)

# range with start == stop — empty
r6 = range(5, 5)
assert(r6.len == 0)

# range with start > stop, default step=1 — empty
r7 = range(8, 2)
assert(r7.len == 0)

# range(start, stop, step) — positive step
r8 = range(0, 10, 2)
assert(r8.len == 5)
assert(r8[0] == 0)
assert(r8[4] == 8)

# range with step=1 (default)
r9 = range(0, 5, 1)
assert(r9.len == 5)
assert(r9[4] == 4)

# range with large step
r10 = range(0, 100, 25)
assert(r10.len == 4)
assert(r10[0] == 0)
assert(r10[3] == 75)

# range with negative step (descending)
r11 = range(5, 0, -1)
assert(r11.len == 5)
assert(r11[0] == 5)
assert(r11[4] == 1)

# range with negative step, stop < start
r12 = range(10, 0, -3)
assert(r12[0] == 10)
assert(r12[1] == 7)
assert(r12[2] == 4)
assert(r12[3] == 1)
assert(r12.len == 4)

# range with step=0 throws
try {
    range(0, 10, 0)
    assert(false, "range step=0 should throw")
} catch e {
    assert(true)
}

# Type mismatch: non-int args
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

# Return type is always list of ints
assert(type(range(5)).name == "list")
assert(type(range(5)[0]).name == "int")

print("test_range: PASS")
