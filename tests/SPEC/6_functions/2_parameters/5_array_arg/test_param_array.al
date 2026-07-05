#!al
function F(arr) {
  arr.push(4)
  return arr
}
result = F([1, 2, 3])
assert(result.len == 4)
<: "PASS: §6.2.5 array param\n"
