#!al

# get

d = {"a": 1}
assert(d.get("a") == 1)
assert(d.get("b") == void)
assert(d.get("b", 99) == 99)

<: "PASS: get\n"
