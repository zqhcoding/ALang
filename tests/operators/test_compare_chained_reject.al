#!al
# Guard: chained relational comparisons are a compile error. The chain used to
# evaluate as (a < b) < c, ordering a bool against the right operand with
# unreliable results; the compiler now rejects it and asks for &&. The
# parenthesized form is rejected too (the parser keeps no paren node).
x = 5
r = 0 < x < 10
<: "unreachable"
