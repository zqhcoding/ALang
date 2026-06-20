#!al

# §10.5.11: empty

d0 = {}
assert(d0.empty())
d1 = {"a": 1}
assert(!d1.empty())

<: "PASS: §10.5.11 empty\n"
