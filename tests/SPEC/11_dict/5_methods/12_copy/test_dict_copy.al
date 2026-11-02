#!al

# SPEC 11.5.12: copy

d = {"a": 1}
c = d.copy()
assert(c.len == 1)
assert(c["a"] == 1)

# Original unchanged after modifying copy
d2 = {"a": 1, "b": 2}
c2 = d2.copy()
c2["c"] = 3
assert(d2.len == 2)

<: "PASS: §11.5.12 copy\n"
