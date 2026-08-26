#!al
function F(lst) {
  lst.push(4)
  return lst
}
result = F([1, 2, 3])
assert(result.len == 4)
<: "PASS: §6.2.5 list param\n"
