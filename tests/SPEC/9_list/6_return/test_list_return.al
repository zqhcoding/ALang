#!al

# Function returning list

function F() {
  return [1, 2, 3]
}
result = F()
assert(result[1] == 2)
assert(result.len == 3)
<: "PASS: list return\n"
