#!al

# SPEC 9.2.1: 0-based subscript with negative index

lst = [10, 20, 30, 40, 50]
assert(lst[0] == 10)
assert(lst[2] == 30)
assert(lst[4] == 50)
assert(lst[-1] == 50)
assert(lst[-2] == 40)
<: "PASS: §9.2.1 subscript access\n"
