#!al

# SPEC 11.5.11: empty

d0 = {}
assert(d0.empty())
d1 = {"a": 1}
assert(!d1.empty())

<: "PASS: §11.5.11 empty\n"
