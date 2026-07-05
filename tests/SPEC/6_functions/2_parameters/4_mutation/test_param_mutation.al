#!al
function F(x) {
  x = x + 1
  return x
}
assert(F(5) == 6)
<: "PASS: §6.2.4 param mutation\n"
