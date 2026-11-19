#!al

# filter

function IsEven(x) {
  return x % 2 == 0
}
lst = [1, 2, 3, 4]
result = lst.filter(IsEven)
assert(result.len == 2)
assert(result[0] == 2)
assert(result[1] == 4)
<: "PASS: filter\n"
