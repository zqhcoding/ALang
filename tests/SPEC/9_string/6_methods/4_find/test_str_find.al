#!al

# §9.6.4: Find substring

s = "hello world"

# Forward find
assert(s.find("world") == 6)
assert(s.find("hello") == 0)
assert(s.find("o") == 4)
assert(s.find("xyz") == -1)

# Reverse find
assert(s.rFind("o") == 7)
assert(s.rFind("hello") == 0)
assert(s.rFind("l") == 9)
assert(s.rFind("xyz") == -1)

# Contains
assert(s.contains("world"))
assert(!s.contains("xyz"))

<: "PASS: §9.6.4 find\n"
