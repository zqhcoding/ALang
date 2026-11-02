#!al

# SPEC 10.2.2: String concatenation with space

a = "hello"
b = " "
c = "world"
result = a + b + c
assert(result == "hello world")

# Alt: inline space
result = a + " " + c
assert(result == "hello world")

<: "PASS: §10.2.2 concat with space\n"
