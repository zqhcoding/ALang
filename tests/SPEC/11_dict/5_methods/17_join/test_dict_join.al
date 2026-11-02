#!al

# SPEC 11.5.17: join

d = {"a": 1, "b": 2}
s = d.join(",")
assert(type(s).name == "str")

# join follows insertion order (SPEC 11.5.17)
d2 = {"z": 1, "a": 2, "m": 3}
assert(d2.join(",") == "z,a,m")

<: "PASS: §11.5.17 join\n"
