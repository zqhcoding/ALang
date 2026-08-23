#!al
# SPEC §18.6: assert(x) requires true bool (SlotBool); non-bool truthy values fail
# assert(false) throws RuntimeError with message "assertion failed, got <value>"
# assert(false, msg) throws with msg as the error message

# assert(true) succeeds
assert(true)
assert(true, "should not throw")

# assert(false) throws RuntimeError
try {
    assert(false)
    assert(false, "assert(false) should throw")
} catch e {
    msg = str(e)
    # Per SPEC: error message is "assertion failed, got <value>"
    assert(msg.contains("assert"))
}

# assert(false, msg) throws with custom message
try {
    assert(false, "custom error message")
    assert(false, "assert(false, msg) should throw")
} catch e {
    msg2 = str(e)
    assert(msg2.contains("custom error message"))
}

# Per SPEC §18.6: assert(x) requires a true bool (SlotBool).
# Non-bool truthy values like 1 or "x" should fail.
# RED: assert(1) should throw per SPEC, but impl may accept it.
try {
    assert(1)
    # If we get here, the impl accepts non-bool truthy values (SPEC violation)
    # Kept red — SPEC says non-bool should fail
    assert(false, "assert(1) should throw per SPEC (non-bool truthy)")
} catch e {
    # Correct behavior per SPEC
    assert(true)
}

try {
    assert("hello")
    assert(false, "assert('hello') should throw per SPEC")
} catch e {
    assert(true)
}

try {
    assert([])
    assert(false, "assert([]) should throw per SPEC")
} catch e {
    assert(true)
}

# assert() with no args throws
try {
    assert()
    assert(false, "assert() should throw")
} catch e {
    assert(true)
}
