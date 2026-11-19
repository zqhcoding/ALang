#!al

# keys

d = {"a": 1, "b": 2}
ks = d.keys()
assert(ks.len == 2)

# keys() returns keys in insertion order
d2 = {"z": 1, "a": 2, "m": 3}
ks2 = d2.keys()
assert(ks2[0] == "z" && ks2[1] == "a" && ks2[2] == "m")

<: "PASS: keys\n"
