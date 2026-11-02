#!al

# SPEC 10.1: String Definition

s = "hello"
assert(s == "hello")

# Single-quote strings are equivalent
assert('world' == "world")

s2 = 'hello'
assert(s2 == "hello")

# Empty string
empty = ""
assert(empty == "")

# String with spaces
spaced = "  hello world  "
assert(spaced.len == 15)

# Multi-word string
multi = "the quick brown fox"
assert(multi.len == 19)

<: "PASS: §10.1 string definition\n"
