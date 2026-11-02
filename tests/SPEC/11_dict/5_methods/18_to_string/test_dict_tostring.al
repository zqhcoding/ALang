#!al

# SPEC 11.5.18: toString

d = {"a": 1}
s = d.toString()
assert(type(s).name == "str")

<: "PASS: §11.5.18 toString\n"
