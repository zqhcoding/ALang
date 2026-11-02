#!al

# SPEC 12.3.14: join

s = {"a", "b", "c"}
j = s.join(",")
assert(type(j).name == "str")

<: "PASS: §12.3.14 join\n"
