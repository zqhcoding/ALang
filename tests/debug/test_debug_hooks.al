# Test debug.setHook/getHook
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

# setHook(void) clears the hook (the symmetric release for the registration;
# clearHook() is the dedicated form). The stored function is released and
# getHook reads void until something is installed again.
debug.setHook(void)
h4 = debug.getHook()
assert(h4 == void)

# Type mismatch: setHook throws on non-function arg (other than void)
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

# Re-install a hook for the extra-args checks.
debug.setHook(AnotherHook)

# getHook ignores extra args (returns current hook)
r2 = debug.getHook(42)
assert(r2 == AnotherHook)
r3 = debug.getHook("hello")
assert(r3 == AnotherHook)
r4 = debug.getHook(void)
assert(r4 == AnotherHook)

# clearHook() is the dedicated release: it clears like setHook(void), and a
# later setHook installs a fresh hook that getHook reports.
debug.clearHook()
assert(debug.getHook() == void)
debug.setHook(AnotherHook)
assert(debug.getHook() == AnotherHook)
debug.clearHook()
assert(debug.getHook() == void)

print("test_debug_hooks: PASS")
