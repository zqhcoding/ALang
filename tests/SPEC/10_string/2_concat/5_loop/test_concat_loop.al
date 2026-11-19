#!al

# String concatenation in loop

result = ""
arr = ["a", "b", "c"]
for x : arr {
  result = result + x
}
assert(result == "abc")

# Longer loop
result = ""
for x : ["h", "e", "l", "l", "o"] {
  result = result + x
}
assert(result == "hello")

<: "PASS: concat loop\n"
