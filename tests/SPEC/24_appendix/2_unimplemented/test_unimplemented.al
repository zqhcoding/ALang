#!al
# SPEC 24.2: unimplemented features
# Features that silently ignore: static, inline, const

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
<: "PASS: §24.2 unimplemented (silent ignore)\n"
