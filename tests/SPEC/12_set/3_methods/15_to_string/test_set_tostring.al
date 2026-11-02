#!al

# SPEC 12.3.15: toString
# NOTE: spec name is toString, not to_string

s = {1}
t = s.toString()
assert(type(t).name == "str")

<: "PASS: §12.3.15 toString\n"
