# Test setRawMode() builtin - SPEC 18.6
# setRawMode(bool) -> void: enable/disable terminal raw mode

# setRawMode returns void
r1 = setRawMode(true)
assert(r1 == void)

r2 = setRawMode(false)
assert(r2 == void)

# Toggle multiple times
setRawMode(true)
setRawMode(false)
setRawMode(true)
setRawMode(false)

# Type mismatch: setRawMode with non-bool arg
# Per SPEC: arg must be bool; non-bool may throw
try {
    setRawMode(42)
    # If no throw, may be ignored or cause undefined behavior
    assert(true)
} catch e {
    assert(true)
}

try {
    setRawMode("hello")
    assert(true)
} catch e {
    assert(true)
}

try {
    setRawMode(void)
    assert(true)
} catch e {
    assert(true)
}

# No args
try {
    setRawMode()
    assert(true)
} catch e {
    assert(true)
}

print("test_setRawMode: PASS")
