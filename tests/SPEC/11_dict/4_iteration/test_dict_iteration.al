#!al

# SPEC 11.4: dict iteration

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

# Iteration follows insertion order (SPEC 11.4)
d2 = {"z": 1, "a": 2, "m": 3}
ks2 = d2.keys()
assert(ks2[0] == "z" && ks2[1] == "a" && ks2[2] == "m")
vs2 = d2.values()
assert(vs2[0] == 1 && vs2[1] == 2 && vs2[2] == 3)
it2 = d2.items()
assert(it2[0][0] == "z" && it2[2][0] == "m")
acc = ""
for k : iter(d2) {
  acc = acc + k
}
assert(acc == "zam")

<: "PASS: §11.4 dict iteration\n"
