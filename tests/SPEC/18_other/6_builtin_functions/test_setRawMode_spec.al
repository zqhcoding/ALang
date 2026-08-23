#!al
# SPEC §18.6: setRawMode(bool) -> void; enable/disable terminal raw mode

# setRawMode returns void
r1 = setRawMode(true)
assert(r1 == void)

r2 = setRawMode(false)
assert(r2 == void)

# Toggle multiple times
setRawMode(true)
setRawMode(false)

# Type mismatch (impl-defined; may throw or no-op)
try {
    setRawMode(42)
} catch e {
    # Throwing is acceptable
}

try {
    setRawMode("hello")
} catch e {
    assert(true)
}

try {
    setRawMode(void)
} catch e {
    assert(true)
}

try {
    setRawMode()
} catch e {
    assert(true)
}
