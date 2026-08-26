#!al

# §8.7.2: pop

lst = [1, 2, 3]
v = lst.pop()
assert(v == 3)
assert(lst.len == 2)
assert(lst[0] == 1)
assert(lst[1] == 2)
<: "PASS: §8.7.2 pop\n"
