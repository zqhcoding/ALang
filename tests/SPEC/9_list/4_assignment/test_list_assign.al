#!al

# SPEC 9.4: List element assignment

lst = [1, 2, 3]
lst[1] = 99
assert(lst[1] == 99)
assert(lst.len == 3)
<: "PASS: §9.4 list assignment\n"
