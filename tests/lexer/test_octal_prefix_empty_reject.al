#!al
# Guard (spec 2.1): a bare 0o prefix with no octal digit after it is a
# compile error, never a silent decimal 0 plus a glued identifier.
x = 0o
<: "unreachable"
