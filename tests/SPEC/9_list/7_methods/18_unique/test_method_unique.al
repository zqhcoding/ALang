#!al

# SPEC 9.7.18: unique

lst = [1, 2, 2, 3, 1]
u = lst.unique()
assert(u.len == 3)
assert(u[0] == 1)
assert(u[1] == 2)
assert(u[2] == 3)
<: "PASS: §9.7.18 unique\n"
