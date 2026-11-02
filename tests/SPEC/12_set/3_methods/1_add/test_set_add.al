#!al

# SPEC 12.3.1: add

s = {1}
s.add(2)
assert(s.len == 2 && s.contains(2))

# Chainable
s.add(3).add(4)
assert(s.len == 4 && s.contains(3) && s.contains(4))

<: "PASS: §12.3.1 add\n"
