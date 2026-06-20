#!al

# §9.2.6: Number and string concatenation

# String + number concatenation
num = 10
str = "value: "
result = str + num
assert(result == "value: 10")

# Number as first operand
result = 42 + " is the answer"
assert(result == "42 is the answer")

# Multiple concatenations with numbers
result = "n" + 42
assert(result == "n42")

result = "a" + 1 + "b"
assert(result == "a1b")

<: "PASS: §9.2.6 number concat\n"
