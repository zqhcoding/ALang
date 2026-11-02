#!al

# SPEC 11.3: dict .len

d0 = {"x": 1, "y": 2}
assert(d0.len == 2)

d = {"a": 1, "b": 2, "c": 3}
assert(d.len == 3)

<: "PASS: §11.3 dict .len\n"
