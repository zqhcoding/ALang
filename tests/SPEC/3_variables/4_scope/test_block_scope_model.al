#!al
# SPEC 3.4: blocks do not introduce scope (function-level scope model).
# Variables created inside if/while/for bodies stay visible after the block;
# reads/writes of outer variables take effect in place.
if true {
    block_var = 1
}
assert(block_var == 1, "if-block variable survives: " + str(block_var))

i = 0
while i < 3 {
    while_var = i
    i += 1
}
assert(while_var == 2, "while-block variable survives: " + str(while_var))

for k : [1, 2, 3] {
    for_var = k * 10
}
assert(for_var == 30, "for-block variable survives: " + str(for_var))

# in-place read/write of an outer variable from inside a block
total = 0
for k : [1, 2, 3] {
    total += k
}
assert(total == 6, "outer write took effect in place: " + str(total))
<: "PASS: 3.4 function-level scope model"
