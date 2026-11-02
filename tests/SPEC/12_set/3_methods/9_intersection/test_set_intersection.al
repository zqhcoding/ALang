#!al

# SPEC 12.3.9: intersection

s1 = {1, 2, 3}
s2 = {2, 3, 4}
i = s1.intersection(s2)
assert(i.len == 2 && i.contains(2) && i.contains(3))

# Original sets unchanged
assert(s1.len == 3 && s2.len == 3)

<: "PASS: §12.3.9 intersection\n"
