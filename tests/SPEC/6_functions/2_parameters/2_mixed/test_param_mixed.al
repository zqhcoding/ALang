#!al
function F(a, b = 10) {
  return a + b
}
assert(F(5) == 15)
assert(F(5, 20) == 25)
<: "PASS: §6.2.2 mixed required+default params\n"
