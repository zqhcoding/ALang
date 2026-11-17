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

# The ternary operator (cond ? a : b) is outside this section's surface.

<: "PASS: §3.6 void type\n"
