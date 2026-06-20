#!al

# §2.6: array literals

# Basic array
arr = [1, 2, 3]
assert(arr.len == 3)
assert(arr[0] == 1)
assert(arr[1] == 2)
assert(arr[2] == 3)
<: "PASS: basic array [1,2,3]\n"

# Empty array
empty = []
assert(empty.len == 0)
<: "PASS: empty array []\n"

# Mixed types
mixed = [1, 2.5, "text", true]
assert(mixed.len == 4)
assert(mixed[0] == 1)
assert(mixed[2] == "text")
<: "PASS: mixed type array\n"

# Nested array
nested = [[1, 2], [3, 4]]
assert(nested[0][1] == 2)
assert(nested[1][0] == 3)
<: "PASS: nested array\n"

# Single-element array
single = [42]
assert(single.len == 1)
assert(single[0] == 42)
<: "PASS: single-element array [42]\n"
