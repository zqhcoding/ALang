#!al

# SPEC 10.6.9: String reverse

s = "hello"
assert(s.reverse() == "olleh")

# Palindrome
s2 = "racecar"
assert(s2.reverse() == "racecar")

# Empty string
e = ""
assert(e.reverse() == "")

# Single char
c = "a"
assert(c.reverse() == "a")

# Two chars
c2 = "ab"
assert(c2.reverse() == "ba")

<: "PASS: §10.6.9 reverse\n"
