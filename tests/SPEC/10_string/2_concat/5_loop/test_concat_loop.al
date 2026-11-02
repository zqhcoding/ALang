#!al

# SPEC 10.2.5: String concatenation in loop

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

<: "PASS: §10.2.5 concat loop\n"
