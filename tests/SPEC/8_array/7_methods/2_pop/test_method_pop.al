#!al

# §8.7.2: pop

arr = [1, 2, 3]
v = arr.pop()
assert(v == 3)
assert(arr.len == 2)
assert(arr[0] == 1)
assert(arr[1] == 2)
<: "PASS: §8.7.2 pop\n"
