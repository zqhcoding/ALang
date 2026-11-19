#!al
# Mixed type list
lst = [1, 2.5, "text", true, [1, 2]]
assert(lst[0] == 1)
assert(lst[1] == 2.5)
assert(lst[2] == "text")
assert(lst[3])
assert(lst[4][1] == 2)
<: "PASS: mixed type list\n"
