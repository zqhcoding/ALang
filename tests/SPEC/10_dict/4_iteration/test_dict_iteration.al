#!al

# §10.4: dict iteration

d = {"a": 1, "b": 2}

# Iterate keys with for-in (using d.keys())
count = 0
for k : d.keys() {
  count = count + 1
}
assert(count == 2)

# keys()
ks = d.keys()
assert(ks.len == 2)

# values()
vs = d.values()
assert(vs.len == 2)

# items()
items = d.items()
assert(items.len == 2)

<: "PASS: §10.4 dict iteration\n"
