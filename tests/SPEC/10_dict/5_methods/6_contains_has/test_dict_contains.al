#!al

# §10.5.6: contains / has

d = {"a": 1}
assert(d.contains("a"))
assert(!d.contains("b"))
assert(d.has("a"))

<: "PASS: §10.5.6 contains/has\n"
