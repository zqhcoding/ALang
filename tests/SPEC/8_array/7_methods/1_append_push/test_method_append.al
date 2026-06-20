#!al

# §8.7.1: append / push

arr = [1, 2]
arr.append(3)
assert(arr.len == 3)
assert(arr[2] == 3)
arr.push(4)
assert(arr.len == 4)
assert(arr[3] == 4)
<: "PASS: §8.7.1 append/push\n"
