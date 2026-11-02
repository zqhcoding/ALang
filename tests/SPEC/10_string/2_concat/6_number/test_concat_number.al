#!al

# SPEC 10.2.6: number + string is a TypeError (SPEC 4.2 -- no implicit
# concatenation). Use str(x) or f-strings to build strings from numbers.

# str + number: TypeError
num = 10
s = "value: "
caught = false
try {
  result = s + num
} catch e {
  caught = true
  assert(e.message.contains("cannot be added"))
}
assert(caught, "str + num must throw a TypeError")

# number + string: TypeError too (both directions)
caught = false
try {
  result = 42 + " is the answer"
} catch e {
  caught = true
}
assert(caught, "num + str must throw a TypeError")

# Explicit conversion is the supported form
result = s + str(num)
assert(result == "value: 10")

result = str(42) + " is the answer"
assert(result == "42 is the answer")

# f-string is the idiomatic form
result = %"value: {num}"
assert(result == "value: 10")

<: "PASS: §10.2.6 number concat (strict)\n"
