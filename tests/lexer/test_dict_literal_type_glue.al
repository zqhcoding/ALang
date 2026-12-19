#!al
# Guard: a dict literal whose value position holds a bare scalar type name
# must stay a dict. The literal-type suffix glue used to eat the colon when it
# directly follows the key (the `{1:int}` spelling), silently producing the
# set {1}; the spaced spelling is the passing control.
d = {1 : int}
assert(str(type(d)) == "dict", "spaced form broken: " + str(type(d)))
intValue = 10
d2 = {1: intValue}
assert(str(type(d2)) == "dict" && d2[1] == 10, "identifier-valued form broken: " + str(type(d2)))
d3 = {1:int}
assert(str(type(d3)) == "dict", "{1:int} was glued into a set, got " + str(type(d3)))
s = {1}
assert(str(type(s)) == "set", "plain set literal broken: " + str(type(s)))
println("PASS dict literal type glue")
