#!al

# SPEC 10.6.3: Trim whitespace

s = "  hello  "
assert(s.trim() == "hello")

# No whitespace
s2 = "hello"
assert(s2.trim() == "hello")

# Only whitespace
s3 = "   "
assert(s3.trim() == "")

# Trim with tabs
s4 = "\thello\t"
assert(s4.trim() == "hello")

# Trim with newlines
s5 = "\nhello\n"
assert(s5.trim() == "hello")

<: "PASS: §10.6.3 trim\n"
