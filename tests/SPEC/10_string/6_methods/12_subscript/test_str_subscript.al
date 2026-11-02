#!al

# SPEC 10.6.12: String subscript access

s = "hello"
assert(s[0] == "h")
assert(s[4] == "o")

# Negative indices
assert(s[-1] == "o")
assert(s[-2] == "l")
assert(s[-5] == "h")

# Positive indices
assert(s[1] == "e")
assert(s[2] == "l")
assert(s[3] == "l")
assert(s[4] == "o")

<: "PASS: §10.6.12 subscript\n"
