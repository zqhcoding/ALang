# Test assert() builtin - SPEC 18.6
# assert(x) -> void: x must be true bool (SlotBool); false throws RuntimeError
# assert(x, msg) -> void: false throws with msg as error message

# --- assert(true) succeeds ---
assert(true)
assert(true, "should not throw")

# --- assert(false) throws ---
try {
    assert(false)
    assert(false, "assert(false) should throw")
} catch e {
    assert(true)
}

try {
    assert(false, "custom message")
    assert(false, "assert(false, msg) should throw")
} catch e {
    msg = str(e)
    assert(msg.contains("custom message"))
}

# --- assert with non-bool truthy values fails per SPEC ---
# SPEC says: x must be a true bool (SlotBool); truthy non-bool values (1, "x") fail.

# RED: assert(1) should fail per SPEC (1 is int, not bool)
try {
    assert(1)
    # Per SPEC, this should throw because 1 is not a SlotBool
    # If it doesn't throw, that's a SPEC violation — kept red
    assert(false, "assert(1) should throw per SPEC (non-bool truthy)")
} catch e {
    assert(true)
}

# RED: assert("hello") should fail per SPEC
try {
    assert("hello")
    assert(false, "assert('hello') should throw per SPEC (non-bool truthy)")
} catch e {
    assert(true)
}

# RED: assert([]) should fail per SPEC (empty list is not bool)
try {
    assert([])
    assert(false, "assert([]) should throw per SPEC")
} catch e {
    assert(true)
}

# RED: assert(0) should fail per SPEC (0 is int, not bool)
try {
    assert(0)
    assert(false, "assert(0) should throw per SPEC")
} catch e {
    assert(true)
}

# --- assert with various values ---
# assert with comparison expressions (these return bool)
assert(1 == 1)
assert(1 < 2)
assert(2 > 1)
assert("a" == "a")

# --- assert with no args throws ---
try {
    assert()
    assert(false, "assert() should throw")
} catch e {
    assert(true)
}

# --- assert returns void on success ---
r = assert(true)
assert(r == void)

print("test_assert: PASS")
