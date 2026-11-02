#!al

# SPEC 9.7.17: flatten

lst = [[1, 2], [3, [4]]]
f = lst.flatten()
assert(f.len == 4)
assert(f[0] == 1)
assert(f[1] == 2)
assert(f[2] == 3)
<: "PASS: §9.7.17 flatten\n"
