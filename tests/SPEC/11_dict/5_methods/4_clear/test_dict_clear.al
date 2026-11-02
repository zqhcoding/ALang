#!al

# SPEC 11.5.4: clear

d = {"a": 1}
d.clear()
assert(d.len == 0)
assert(d.empty())

<: "PASS: §11.5.4 clear\n"
