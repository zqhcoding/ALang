#!al
# Bare {} blocks introduce scopes; control-flow statement bodies bind
# through to the enclosing scope. A fresh name created inside a bare block
# goes out of scope at block exit; an assignment to an existing outer
# binding updates that binding instead of shadowing it.
# The out-of-scope half is tested by
# tests/control_flow/test_block_scope_read_after_block.al (a compile-time
# error); this file tests assignments to existing outer bindings.
total = 0
for k : [1, 2, 3] {
    total += k
}
assert(total == 6, "outer write took effect in place: " + str(total))

acc = 0
if true {
    acc = acc + 10
}
assert(acc == 10, "the assignment updates the outer binding: " + str(acc))
<: "PASS: block scope rules"
