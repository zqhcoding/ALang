#!al

# join

d = {"a": 1, "b": 2}
s = d.join(",")
assert(type(s).name == "str")

# join follows insertion order
d2 = {"z": 1, "a": 2, "m": 3}
assert(d2.join(",") == "z,a,m")

<: "PASS: join\n"
