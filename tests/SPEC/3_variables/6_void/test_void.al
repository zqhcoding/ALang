#!al
# SPEC 3.6: void type
assert(void == void)
assert(void != 0)
assert(not void)

ok = false
if void { } else { ok = true }
assert(ok)

x = void
assert(x == void)

# TODO: ternary operator (cond ? a : b) not implemented

<: "PASS: §3.6 void type\n"
