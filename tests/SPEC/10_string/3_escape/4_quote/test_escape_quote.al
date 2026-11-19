#!al

# Quote escape sequence

s = "she said \"hello\""
assert(s == "she said \"hello\"")

# Using single quotes to avoid escaping
s2 = 'she said "hello"'
assert(s2 == "she said \"hello\"")

assert(s == s2)

<: "PASS: escape quote\n"
