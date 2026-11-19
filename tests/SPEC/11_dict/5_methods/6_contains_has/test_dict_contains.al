#!al

# contains / has

d = {"a": 1}
assert(d.contains("a"))
assert(!d.contains("b"))
assert(d.has("a"))

<: "PASS: contains/has\n"
