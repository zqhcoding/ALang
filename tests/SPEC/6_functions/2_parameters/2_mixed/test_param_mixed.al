#!al
function f(a, b = 10) {
  return a + b
}
assert(f(5) == 15)
assert(f(5, 20) == 25)
<: "PASS: §6.2.2 mixed required+default params\n"
