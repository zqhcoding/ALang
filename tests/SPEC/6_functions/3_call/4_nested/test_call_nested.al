#!al
function add(a, b) {
  return a + b
}
function triple_add(x) {
  return add(x, add(x, x))
}
result = triple_add(10)
assert(result == 30)
<: "PASS: §6.3.4 nested call\n"
