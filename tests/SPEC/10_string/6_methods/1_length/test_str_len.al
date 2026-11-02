#!al

# SPEC 10.6.1: String length

s = "hello"
assert(s.len == 5)

# Empty string
e = ""
assert(e.len == 0)

# String with spaces
sp = "  hello  "
assert(sp.len == 9)

# Single character
c = "x"
assert(c.len == 1)

s2 = "hello world"
assert(s2.len == 11)

<: "PASS: §10.6.1 str.len\n"
