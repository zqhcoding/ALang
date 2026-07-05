#!al

# §8.6: Function returning array

function F() {
  return [1, 2, 3]
}
result = F()
assert(result[1] == 2)
assert(result.len == 3)
<: "PASS: §8.6 array return\n"
