#!al

# dict access

d = {"a": 1, "b": 2}
assert(d["a"] == 1)

d["c"] = 3
assert(d["c"] == 3)

d["a"] = 100
assert(d["a"] == 100)

<: "PASS: dict access\n"
