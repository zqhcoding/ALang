#!al

# SPEC 12.3.2: remove

s = {1, 2, 3}
s.remove(2)
assert(s.len == 2 && !s.contains(2))

# remove returns self (chainable)
s.remove(1).remove(3)
assert(s.len == 0)

<: "PASS: §12.3.2 remove\n"
