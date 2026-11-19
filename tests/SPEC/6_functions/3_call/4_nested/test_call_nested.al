#!al
function Add(a, b) {
  return a + b
}
function TripleAdd(x) {
  return Add(x, Add(x, x))
}
result = TripleAdd(10)
assert(result == 30)
<: "PASS: nested call\n"
