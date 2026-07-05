#!al

# §8.7.21: reduce

function Add(a, b) {
  return a + b
}
arr = [1, 2, 3, 4]
assert(arr.reduce(Add) == 10)
assert(arr.reduce(Add, 100) == 110)
<: "PASS: §8.7.21 reduce\n"
