#!al

# append / push

lst = [1, 2]
lst.append(3)
assert(lst.len == 3)
assert(lst[2] == 3)
lst.push(4)
assert(lst.len == 4)
assert(lst[3] == 4)
<: "PASS: append/push\n"
