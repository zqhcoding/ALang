#!al

# SPEC 12.3.10: difference

s1 = {1, 2, 3}
s2 = {2, 3, 4}
d = s1.difference(s2)
assert(d.len == 1 && d.contains(1))

# Original sets unchanged
assert(s1.len == 3 && s2.len == 3)

<: "PASS: §12.3.10 difference\n"
