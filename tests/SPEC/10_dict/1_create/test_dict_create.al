#!al

# §10.1: dict create

d = {"a": 1, "b": 2}
assert(d.len == 2)

e = {}
assert(e.len == 0)

f = dict("k", "v")
assert(f.len == 1)

<: "PASS: §10.1 dict create\n"
