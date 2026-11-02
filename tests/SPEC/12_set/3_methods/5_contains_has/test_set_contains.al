#!al

# SPEC 12.3.5: contains / has

s = {1, 2, 3}
assert(s.contains(1))
assert(!s.contains(99))
assert(s.has(2))
assert(!s.has(0))

<: "PASS: §12.3.5 contains/has\n"
