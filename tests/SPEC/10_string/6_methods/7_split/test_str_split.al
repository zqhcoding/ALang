#!al

# SPEC 10.6.7: Split string

s = "a,b,c"
result = s.split(",")
assert(result.len == 3)
assert(result[0] == "a")
assert(result[1] == "b")
assert(result[2] == "c")

# Split on different separator
s2 = "hello world"
result = s2.split(" ")
assert(result.len == 2)
assert(result[0] == "hello")
assert(result[1] == "world")

# Split on single char
s3 = "a-b-c"
result = s3.split("-")
assert(result.len == 3)

# Split with no separator in string
s4 = "hello"
result = s4.split(",")
assert(result.len == 1)
assert(result[0] == "hello")

<: "PASS: §10.6.7 split\n"
