#!al

# §8.2.1: 0-based subscript with negative index

arr = [10, 20, 30, 40, 50]
assert(arr[0] == 10)
assert(arr[2] == 30)
assert(arr[4] == 50)
assert(arr[-1] == 50)
assert(arr[-2] == 40)
<: "PASS: §8.2.1 subscript access\n"
