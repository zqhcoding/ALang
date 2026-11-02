#!al

# SPEC 10.6.5: Prefix/suffix detection

s = "hello world"

# startsWith
assert(s.startsWith("hello"))
assert(s.startsWith("h"))

# endsWith
assert(s.endsWith("world"))
assert(s.endsWith("d"))

# Negative tests
assert(not s.startsWith("world"))
assert(not s.endsWith("hello"))

# With non-matching prefixes
s2 = "hello"
assert(not s2.startsWith("el"))
assert(not s2.endsWith("el"))

<: "PASS: §10.6.5 prefix suffix\n"
