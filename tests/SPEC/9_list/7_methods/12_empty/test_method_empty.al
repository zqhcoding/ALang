#!al

# SPEC 9.7.12: empty

e = []
assert(e.empty())
ne = [1]
assert(!ne.empty())
<: "PASS: §9.7.12 empty\n"
