#!al

# remove

d = {"a": 1, "b": 2}
d.remove("a")
assert(d.len == 1)
assert(!d.contains("a"))

<: "PASS: remove\n"
