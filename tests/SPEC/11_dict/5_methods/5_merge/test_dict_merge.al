#!al

# SPEC 11.5.5: merge

d1 = {"a": 1}
d2 = {"b": 2}
d1.merge(d2)
assert(d1.len == 2)
assert(d1["b"] == 2)

# Merge overwrites existing keys
d3 = {"a": 1}
d3.merge({"b": 2, "a": 10})
assert(d3["a"] == 10)
assert(d3["b"] == 2)

<: "PASS: §11.5.5 merge\n"
