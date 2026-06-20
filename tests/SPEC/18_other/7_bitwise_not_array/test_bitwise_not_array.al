#!al
# §18.7: ~ operator on arrays (reverse)
arr = [1, 2, 3]
result = ~arr
assert(result.len == 3)
assert(result[0] == 3)
assert(result[1] == 2)
assert(result[2] == 1)

empty = []
result2 = ~empty
assert(result2.len == 0)

# Original unchanged
assert(arr[0] == 1 && arr.len == 3)

<: "PASS: §18.7 ~ array reverse\n"
