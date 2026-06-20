#!al
# §18.9: unimplemented features
# Features that silently ignore: static, inline, const

static function helper() { return 1 }
x = helper()
assert(x == 1)

inline function Fast() { return 2 }
y = Fast()
assert(y == 2)

const MAX = 100
z = MAX
assert(z == 100)

function f() { return 42 }
const C = f()
assert(C == 42)

# Note: ternary (cond ? a : b) and goto are parse errors, not tested here
<: "PASS: §18.9 unimplemented (silent ignore)\n"
