#!al

# §10.1: dict create

d = {"a": 1, "b": 2}
assert(d.len == 2)

e = {}
assert(e.len == 0)

f = dict("k", "v")
assert(f.len == 1)

# Dicts keep insertion order (SPEC 10.1)
g = {"z": 1, "a": 2}
assert(g.keys()[0] == "z" && g.keys()[1] == "a")

<: "PASS: §10.1 dict create\n"
