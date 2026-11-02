#!al

# SPEC 10.6.13: char() -- complete UTF-8 character access

s = "hello"
assert(s.char(0) == "h")
assert(s.char(4) == "o")

# Negative index
assert(s.char(-1) == "o")
assert(s.char(-5) == "h")

# For ASCII strings, char(i) == s[i]
assert(s.char(0) == s[0])
assert(s.char(1) == s[1])

<: "PASS: §10.6.13 char\n"
