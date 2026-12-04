#!al
# assert(cond, msg) -- truthy check, signature (any[, str]) -> void
# Truthy values pass; falsy values throw AssertionError.
# Default failure message: "assertion failed, got <value>"; a msg argument replaces it.

# truthy values pass (no bool requirement)
assert(true)
assert(true, "should not throw")
assert(1)
assert("x")
assert(0.5)
assert([0])

# falsy values throw AssertionError with the default message
try {
    assert(false)
    assert(false, "assert(false) should throw")
} catch e {
    assert(type(e).name == "AssertionError", "expected AssertionError, got: " + type(e).name)
    assert(str(e).contains("assertion failed, got false"), "default message, got: " + str(e))
}

try {
    assert(0)
    assert(false, "assert(0) should throw")
} catch e {
    assert(str(e).contains("assertion failed, got 0"), "got: " + str(e))
}

try {
    assert("")
    assert(false, "assert('') should throw")
} catch e {
    assert(str(e).contains("assertion failed"), "got: " + str(e))
}

try {
    assert(void)
    assert(false, "assert(void) should throw")
} catch e {
    assert(str(e).contains("assertion failed, got void"), "got: " + str(e))
}

# a msg argument replaces the default message
try {
    assert(false, "custom error message")
    assert(false, "assert(false, msg) should throw")
} catch e {
    assert(str(e).contains("custom error message"), "got: " + str(e))
}

# container values count as truthy (VM IsTruthy: objects always truthy)
assert([])
assert([0])
assert({})
assert(set())

# zero-arg assert() rejects like every other fixed-arity builtin: a missing
# condition is a TypeError, not a silent no-op
raised = false
try {
    assert()
} catch e : TypeError {
    raised = true
}
assert(raised, "assert() with no condition must raise TypeError")
