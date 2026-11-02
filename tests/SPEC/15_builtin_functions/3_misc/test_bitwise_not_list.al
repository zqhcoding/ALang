#!al
# SPEC 15.3: ~ operator on lists (reverse)
lst = [1, 2, 3]
result = ~lst
assert(result.len == 3)
assert(result[0] == 3)
assert(result[1] == 2)
assert(result[2] == 1)

empty = []
result2 = ~empty
assert(result2.len == 0)

# Original unchanged
assert(lst[0] == 1 && lst.len == 3)

<: "PASS: §15.3 ~ list reverse\n"
