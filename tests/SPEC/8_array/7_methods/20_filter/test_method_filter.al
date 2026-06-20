#!al

# §8.7.20: filter

function isEven(x) {
  return x % 2 == 0
}
arr = [1, 2, 3, 4]
result = arr.filter(isEven)
assert(result.len == 2)
assert(result[0] == 2)
assert(result[1] == 4)
<: "PASS: §8.7.20 filter\n"
