#!al
# SPEC 23.2: reserved keywords
# static/inline are recognized but silently ignored; const (variable form)
# is a read-only binding (see 3.5). do/goto are parse errors (not asserted

static function Helper() { return 1 }
x = Helper()
assert(x == 1)

inline function Fast() { return 2 }
y = Fast()
assert(y == 2)

const MAX = 100
z = MAX
assert(z == 100)

function F() { return 42 }
const C = F()
assert(C == 42)

# Note: ternary (cond ? a : b) and goto are parse errors, not tested here
<: "PASS: 21.2 reserved keywords (silent ignore)\n"
