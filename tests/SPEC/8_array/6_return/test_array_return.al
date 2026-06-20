#!al

# §8.6: Function returning array

function f() {
  return [1, 2, 3]
}
result = f()
assert(result[1] == 2)
assert(result.len == 3)
<: "PASS: §8.6 array return\n"
