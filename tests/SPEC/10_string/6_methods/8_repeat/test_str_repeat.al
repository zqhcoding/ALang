#!al

# SPEC 10.6.8: String repeat

s = "ab"
assert(s.repeat(3) == "ababab")

# Repeat once
s2 = "hello"
assert(s2.repeat(1) == "hello")

# Repeat zero times
assert(s2.repeat(0) == "")

# Repeat single char
s3 = "x"
assert(s3.repeat(5) == "xxxxx")

# Repeat with variable
s4 = "ha"
result = s4.repeat(2)
assert(result == "haha")

<: "PASS: §10.6.8 repeat\n"
