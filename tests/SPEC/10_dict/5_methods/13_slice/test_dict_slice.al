#!al

# §10.5.13: slice

d = {"a": 1, "b": 2, "c": 3}
s = d.slice(["a", "c"])
assert(s.len == 2)
assert(s["a"] == 1)
assert(s["c"] == 3)

<: "PASS: §10.5.13 slice\n"
