#!al

# §10.2: dict access

d = {"a": 1, "b": 2}
assert(d["a"] == 1)

d["c"] = 3
assert(d["c"] == 3)

d["a"] = 100
assert(d["a"] == 100)

<: "PASS: §10.2 dict access\n"
