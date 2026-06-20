#!al

# §8.7.21: reduce

function add(a, b) {
  return a + b
}
arr = [1, 2, 3, 4]
assert(arr.reduce(add) == 10)
assert(arr.reduce(add, 100) == 110)
<: "PASS: §8.7.21 reduce\n"
