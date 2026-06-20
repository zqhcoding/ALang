#!al

# §8.7.4: remove

arr = [1, 2, 3]
arr.remove(2)
assert(arr.len == 2)
assert(arr[0] == 1)
assert(arr[1] == 3)
<: "PASS: §8.7.4 remove\n"
