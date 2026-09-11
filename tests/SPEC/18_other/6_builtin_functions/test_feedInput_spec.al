#!al
# SPEC §18.6: feedInput(str) -> void; prepends input to internal queue

# feedInput returns void
r = feedInput("hello\n")
assert(r == void)
# Consume the queued "hello\n"
hello_line = readLine()
assert(hello_line.contains("hello"))

# Multiple feedInput calls append to queue
feedInput("first\n")
feedInput("second\n")

l1 = readLine()
l2 = readLine()
assert(l1.contains("first"))
assert(l2.contains("second"))

# feedInput(void) closes the input stream (EOF sentinel); feedInput
# itself returns void
r2 = feedInput(void)
assert(r2 == void)

# feedInput with multi-line string
feedInput("a\nb\nc\n")
ml1 = readLine()
ml2 = readLine()
ml3 = readLine()
assert(ml1.contains("a"))
assert(ml2.contains("b"))
assert(ml3.contains("c"))

# Type mismatch (impl-defined)
try {
    feedInput(42)
} catch e {
    assert(true)
}

try {
    feedInput(void)
} catch e {
    assert(true)
}
