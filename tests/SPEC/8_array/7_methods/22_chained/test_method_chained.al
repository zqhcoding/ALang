#!al

# §8.7.22: Method chaining

arr = [3, 1, 4, 1, 5]
arr.sort().reverse()
assert(arr[0] == 5)
assert(arr[1] == 4)
assert(arr[2] == 3)
assert(arr[3] == 1)
assert(arr[4] == 1)
<: "PASS: §8.7.22 chained\n"
