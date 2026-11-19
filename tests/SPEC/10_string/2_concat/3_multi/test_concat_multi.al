#!al

# Multi-string concatenation

result = "a" + "b" + "c"
assert(result == "abc")

result = "a" + "b" + "c" + "d" + "e"
assert(result == "abcde")

# Chain with variables
x = "x"
y = "y"
z = "z"
result = x + y + z
assert(result == "xyz")

<: "PASS: multi concat\n"
