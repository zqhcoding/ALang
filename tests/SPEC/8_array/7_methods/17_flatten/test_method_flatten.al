#!al

# §8.7.17: flatten

arr = [[1, 2], [3, [4]]]
f = arr.flatten()
assert(f.len == 4)
assert(f[0] == 1)
assert(f[1] == 2)
assert(f[2] == 3)
<: "PASS: §8.7.17 flatten\n"
