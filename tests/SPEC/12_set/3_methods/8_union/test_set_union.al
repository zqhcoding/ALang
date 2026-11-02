#!al

# SPEC 12.3.8: union

s1 = {1, 2}
s2 = {2, 3}
u = s1.union(s2)
assert(u.len == 3 && u.contains(1) && u.contains(3))

# Original sets unchanged
assert(s1.len == 2 && s2.len == 2)

<: "PASS: §12.3.8 union\n"
