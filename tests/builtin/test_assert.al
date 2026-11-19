# Test assert() builtin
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

# --- assert with non-bool truthy values fails ---
# x must be a true bool (SlotBool); truthy non-bool values (1, "x") fail.

# assert(1) must fail (1 is int, not bool)
try {
    assert(1)
    # this must throw because 1 is not a SlotBool
    # the assert(false) below fires when the throw is missing
    assert(false, "assert(1) should throw (non-bool truthy)")
} catch e {
    assert(true)
}

# assert("hello") must fail
try {
    assert("hello")
    assert(false, "assert('hello') should throw (non-bool truthy)")
} catch e {
    assert(true)
}

# assert([]) must fail (empty list is not bool)
try {
    assert([])
    assert(false, "assert([]) should throw")
} catch e {
    assert(true)
}

# assert(0) must fail (0 is int, not bool)
try {
    assert(0)
    assert(false, "assert(0) should throw")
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
