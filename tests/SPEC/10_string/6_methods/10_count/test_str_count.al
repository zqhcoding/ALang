#!al

# SPEC 10.6.10: Count non-overlapping occurrences

s = "hello"
assert(s.count("l") == 2)
assert(s.count("h") == 1)
assert(s.count("o") == 1)
assert(s.count("x") == 0)

# Multi-char substrings
s2 = "abcabc"
assert(s2.count("abc") == 2)
s3 = "aaaaa"
assert(s3.count("aa") == 2)

# Empty string count
e = ""
assert(e.count("a") == 0)
assert(s.count("") == 6)

<: "PASS: §10.6.10 count\n"
