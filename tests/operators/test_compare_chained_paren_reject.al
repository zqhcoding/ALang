#!al
# Guard: the explicitly parenthesized chained form is rejected the same way as
# the bare chain. The parser keeps no paren node, so (0 < x) < 10 builds the
# same AST as 0 < x < 10 and hits the same compile error.
x = 5
r = (0 < x) < 10
<: "unreachable"
