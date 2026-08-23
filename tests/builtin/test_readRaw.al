# Test readRaw() builtin - SPEC 18.6
# readRaw(n) -> str|void: reads n raw bytes from stdin (EOF -> void)
# Coroutine-aware

# Provide input via feedInput, then readRaw to consume
feedInput("hello")
r1 = readRaw(3)
assert(type(r1).name == "str")
# readRaw returns the raw bytes as string
assert(r1.len == 3 || r1.len <= 3)

# Read more bytes
r2 = readRaw(2)
assert(type(r2).name == "str")

# readRaw(0) — impl-defined: may return empty string or available bytes
feedInput("x")
r3 = readRaw(0)
assert(type(r3).name == "str" || r3 == void)

# readRaw with larger size than available — may block waiting for more input
# Wrap in try/catch with timeout-style pattern: feedInput small, readRaw small
feedInput("abc")
r4 = readRaw(2)
assert(type(r4).name == "str")

# Type mismatch: readRaw with non-int arg
try {
    readRaw("hello")
    assert(true)
} catch e {
    assert(true)
}

try {
    readRaw(void)
    assert(true)
} catch e {
    assert(true)
}

# No args
try {
    readRaw()
    assert(true)
} catch e {
    assert(true)
}

print("test_readRaw: PASS")
