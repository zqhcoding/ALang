#!al

# SPEC 10.2.1: Basic string concatenation

result = "hello" + "world"
assert(result == "helloworld")

str1 = "hello"
str2 = "world"
result = str1 + str2
assert(result == "helloworld")

<: "PASS: §10.2.1 basic concat\n"
