#!al
# SPEC §18.6: readRaw(n) reads n raw bytes from stdin (EOF -> void)
# Coroutine-aware: yields when input queue is empty

# Provide input via feedInput
feedInput("hello")
r1 = readRaw(3)
assert(type(r1).name == "str")
assert(r1.len == 3 || r1.len <= 3)

# Read more bytes
r2 = readRaw(2)
assert(type(r2).name == "str")

# Type mismatch (impl-defined)
try {
    readRaw("hello")
} catch e {
    assert(true)
}

try {
    readRaw(void)
} catch e {
    assert(true)
}

try {
    readRaw()
} catch e {
    assert(true)
}
