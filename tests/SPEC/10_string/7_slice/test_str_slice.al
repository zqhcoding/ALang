#!al

# SPEC 10.7: String/array slice

s = "hello world"

# Basic slice
assert(s.slice(0, 5) == "hello")
assert(s[0:5] == "hello")

# Slice with step
assert(s[6:] == "world")
assert(s[:5] == "hello")

# Full copy
assert(s[:] == "hello world")

# Step slicing
assert(s[::2] == "hlowrd")
assert(s[::-1] == "dlrow olleh")
# s[1:7:2]: indices 1,3,5 → "e", "l", " " = "el "
assert(s[1:7:2] == "el ")

# Negative indices
assert(s[-5:] == "world")
assert(s[:-5] == "hello ")

# Single range
assert(s[1:4] == "ell")
assert(s[6:11] == "world")

<: "PASS: §10.7 slice\n"
