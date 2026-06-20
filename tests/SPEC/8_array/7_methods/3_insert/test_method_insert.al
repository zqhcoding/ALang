#!al

# §8.7.3: insert

arr = [1, 3]
arr.insert(1, 2)
assert(arr.len == 3)
assert(arr[0] == 1)
assert(arr[1] == 2)
assert(arr[2] == 3)
<: "PASS: §8.7.3 insert\n"
