#!al

# SPEC 9.7.22: Method chaining

lst = [3, 1, 4, 1, 5]
lst.sort().reverse()
assert(lst[0] == 5)
assert(lst[1] == 4)
assert(lst[2] == 3)
assert(lst[3] == 1)
assert(lst[4] == 1)
<: "PASS: §9.7.22 chained\n"
