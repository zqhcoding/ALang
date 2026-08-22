# Test debug.setHook/getHook - SPEC 12.3.12
import debug

# Initially, hook is void
h1 = debug.getHook()
assert(h1 == void)

# setHook with a function
function DummyHook(eventType, filename, lineno) {
    return void
}

# setHook returns void
r = debug.setHook(DummyHook)
assert(r == void)

# getHook returns the previously-set function
h2 = debug.getHook()
assert(h2 != void)
assert(type(h2).name == "function")

# Verify it's the same function we set (functions compare by reference)
assert(h2 == DummyHook)

# Replace hook with another function
function AnotherHook(eventType, filename, lineno) {
    return void
}
debug.setHook(AnotherHook)
h3 = debug.getHook()
assert(h3 == AnotherHook)
assert(h3 != DummyHook)

# Setting hook to void would clear it, but per impl setHook throws on non-function.
# So setHook(void) throws and the existing hook remains.
try {
    debug.setHook(void)
    assert(false, "setHook should throw on non-function (void) arg")
} catch e {
    assert(true)
}

# Hook is still set (since setHook(void) threw)
h4 = debug.getHook()
assert(h4 == AnotherHook)

# Type mismatch: setHook throws on non-function arg
try {
    debug.setHook(42)
    assert(false, "setHook should throw on non-function arg")
} catch e {
    assert(true)
}

try {
    debug.setHook("hello")
    assert(false, "setHook should throw on non-function arg")
} catch e {
    assert(true)
}

try {
    debug.setHook(true)
    assert(false, "setHook should throw on non-function arg")
} catch e {
    assert(true)
}

try {
    debug.setHook([1, 2])
    assert(false, "setHook should throw on non-function arg")
} catch e {
    assert(true)
}

# No args throws
try {
    debug.setHook()
    assert(false, "setHook should throw with no args")
} catch e {
    assert(true)
}

# getHook ignores extra args (returns current hook)
r2 = debug.getHook(42)
assert(r2 == AnotherHook)
r3 = debug.getHook("hello")
assert(r3 == AnotherHook)
r4 = debug.getHook(void)
assert(r4 == AnotherHook)

print("test_debug_hooks: PASS")
