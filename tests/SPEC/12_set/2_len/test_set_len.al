#!al

# SPEC 12.2: Set .len

s = {1, 2}
assert(s.len == 2)
assert(set().len == 0)
s2 = {42}
assert(s2.len == 1)

<: "PASS: §12.2 set len\n"
