#!al
# Guard: a bare 0b prefix with no binary digit after it is a
# compile error, never a silent decimal 0 plus a glued identifier.
x = 0b
<: "unreachable"
