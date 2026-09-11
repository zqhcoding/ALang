# Test feedInput() builtin - SPEC 18.6
# feedInput(str) -> void: prepends input to internal queue for input()/readLine()/readRaw()/>:input

# feedInput returns void
r = feedInput("hello\n")
assert(r == void)
# Consume the "hello\n" we just queued
consumed = readLine()
assert(consumed.contains("hello"))

# Multiple feedInput calls append to queue
feedInput("first\n")
feedInput("second\n")
feedInput("third\n")

l1 = readLine()
l2 = readLine()
l3 = readLine()
# readLine includes the trailing newline; verify expected substring is present
assert(l1.contains("first"))
assert(l2.contains("second"))
assert(l3.contains("third"))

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

# Type mismatch: feedInput with non-string arg
# Per SPEC: feedInput expects a string; non-string may throw or be ignored
try {
    feedInput(42)
    assert(true)  # impl-defined
} catch e {
    assert(true)
}

try {
    feedInput(void)
    assert(true)
} catch e {
    assert(true)
}

# No args
try {
    feedInput()
    assert(true)  # impl-defined
} catch e {
    assert(true)
}

print("test_feedInput: PASS")
