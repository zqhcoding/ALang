#!al
# reserved keywords
# const (variable form) is a read-only binding (see 3.5). do/goto are parse
# errors (not asserted here). static/inline are guiding compile errors.

function Helper() { return 1 }
x = Helper()
assert(x == 1)

const MAX = 100
z = MAX
assert(z == 100)

function F() { return 42 }
const C = F()
assert(C == 42)

# Note: ternary (cond ? a : b) and goto are parse errors, not tested here
<: "PASS: reserved keywords\n"
