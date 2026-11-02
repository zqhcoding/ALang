#!al

# SPEC 11.5.10: items

d = {"a": 1}
items = d.items()
assert(items.len == 1)
assert(items[0][0] == "a")
assert(items[0][1] == 1)

<: "PASS: §11.5.10 items\n"
