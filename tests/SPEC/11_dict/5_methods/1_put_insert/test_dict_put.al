#!al

# SPEC 11.5.1: put / insert

d = {}
d.put("k", 1)
assert(d["k"] == 1)

# Chainable
d.put("b", 2).put("c", 3)
assert(d.len == 3)

# Alias: insert
d.insert("d", 4)
assert(d["d"] == 4)

<: "PASS: §11.5.1 put/insert\n"
