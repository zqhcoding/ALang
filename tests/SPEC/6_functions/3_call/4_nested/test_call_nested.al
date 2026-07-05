#!al
function Add(a, b) {
  return a + b
}
function TripleAdd(x) {
  return Add(x, Add(x, x))
}
result = TripleAdd(10)
assert(result == 30)
<: "PASS: §6.3.4 nested call\n"
