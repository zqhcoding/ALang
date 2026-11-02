#!al

# SPEC 9.7.19: map

function Double(x) {
  return x * 2
}
lst = [1, 2, 3]
result = lst.map(Double)
assert(result.len == 3)
assert(result[0] == 2)
assert(result[1] == 4)
assert(result[2] == 6)
<: "PASS: §9.7.19 map\n"
