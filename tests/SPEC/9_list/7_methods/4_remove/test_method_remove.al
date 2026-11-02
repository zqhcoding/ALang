#!al

# SPEC 9.7.4: remove

lst = [1, 2, 3]
lst.remove(2)
assert(lst.len == 2)
assert(lst[0] == 1)
assert(lst[1] == 3)
<: "PASS: §9.7.4 remove\n"
