#!al

# SPEC 9.7.16: slice

lst = [0, 1, 2, 3, 4]
s = lst.slice(1, 4)
assert(s.len == 3)
assert(s[0] == 1)
assert(s[1] == 2)
assert(s[2] == 3)
<: "PASS: §9.7.16 slice\n"
