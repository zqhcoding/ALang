#!al
# blocks introduce scopes (Model B block scoping).
# A fresh name created inside if/while/for bodies dies at block exit;
# assignment to an existing outer binding assigns through without shadowing.
# The dies-at-exit half is pinned by test_block_scope_dead.al (compile-time
# error, separate file); this file pins the assign-through half.
total = 0
for k : [1, 2, 3] {
    total += k
}
assert(total == 6, "outer write took effect in place: " + str(total))

acc = 0
if true {
    acc = acc + 10
}
assert(acc == 10, "assign-through reaches the outer binding: " + str(acc))
<: "PASS: block scope model"
