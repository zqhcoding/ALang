#!al

# §8.7.18: unique

arr = [1, 2, 2, 3, 1]
u = arr.unique()
assert(u.len == 3)
assert(u[0] == 1)
assert(u[1] == 2)
assert(u[2] == 3)
<: "PASS: §8.7.18 unique\n"
