#!al
function F(x = 10) {
  return x
}
assert(F() == 10)
assert(F(5) == 5)
<: "PASS: §6.2.1 default parameter\n"
