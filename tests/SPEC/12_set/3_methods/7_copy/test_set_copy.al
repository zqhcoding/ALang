#!al

# SPEC 12.3.7: copy

s = {1, 2, 3}
c = s.copy()
assert(c.len == 3 && c.contains(1))

# Original unchanged
s.add(4)
assert(c.len == 3 && !c.contains(4))

<: "PASS: §12.3.7 copy\n"
