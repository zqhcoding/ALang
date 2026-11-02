#!al

# SPEC 10.6.2: Case conversion

s = "Hello World"
assert(s.upper() == "HELLO WORLD")
assert(s.lower() == "hello world")

# Already uppercase
s2 = "ALREADY"
assert(s2.upper() == "ALREADY")
assert(s2.lower() == "already")

# Already lowercase
s3 = "lower"
assert(s3.upper() == "LOWER")
assert(s3.lower() == "lower")

# Mixed case
s4 = "MiXeD"
assert(s4.upper() == "MIXED")
assert(s4.lower() == "mixed")

<: "PASS: §10.6.2 case convert\n"
