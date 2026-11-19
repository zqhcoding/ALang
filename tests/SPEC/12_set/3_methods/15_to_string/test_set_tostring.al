#!al

# toString
# NOTE: spec name is toString, not to_string

s = {1}
t = s.toString()
assert(type(t).name == "str")

<: "PASS: toString\n"
