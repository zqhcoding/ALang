#!al

# SPEC 9.7.6: index

lst = [10, 20, 30, 20]
assert(lst.index(20) == 1)
assert(lst.index(99) == -1)
<: "PASS: §9.7.6 index\n"
