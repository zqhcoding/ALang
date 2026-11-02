#!al

# SPEC 11.5.3: remove

d = {"a": 1, "b": 2}
d.remove("a")
assert(d.len == 1)
assert(!d.contains("a"))

<: "PASS: §11.5.3 remove\n"
