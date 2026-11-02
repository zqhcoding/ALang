#!al

# SPEC 9.6: Function returning list

function F() {
  return [1, 2, 3]
}
result = F()
assert(result[1] == 2)
assert(result.len == 3)
<: "PASS: §9.6 list return\n"
