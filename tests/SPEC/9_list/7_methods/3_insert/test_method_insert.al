#!al

# SPEC 9.7.3: insert

lst = [1, 3]
lst.insert(1, 2)
assert(lst.len == 3)
assert(lst[0] == 1)
assert(lst[1] == 2)
assert(lst[2] == 3)
<: "PASS: §9.7.3 insert\n"
