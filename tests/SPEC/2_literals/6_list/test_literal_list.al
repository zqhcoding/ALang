#!al

# §2.6: list literals

# Basic list
lst = [1, 2, 3]
assert(lst.len == 3)
assert(lst[0] == 1)
assert(lst[1] == 2)
assert(lst[2] == 3)
<: "PASS: basic list [1,2,3]\n"

# Empty list
empty = []
assert(empty.len == 0)
<: "PASS: empty list []\n"

# Mixed types
mixed = [1, 2.5, "text", true]
assert(mixed.len == 4)
assert(mixed[0] == 1)
assert(mixed[2] == "text")
<: "PASS: mixed type list\n"

# Nested list
nested = [[1, 2], [3, 4]]
assert(nested[0][1] == 2)
assert(nested[1][0] == 3)
<: "PASS: nested list\n"

# Single-element list
single = [42]
assert(single.len == 1)
assert(single[0] == 42)
<: "PASS: single-element list [42]\n"
