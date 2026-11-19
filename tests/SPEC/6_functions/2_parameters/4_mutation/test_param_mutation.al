#!al
function F(x) {
  x = x + 1
  return x
}
assert(F(5) == 6)
<: "PASS: param mutation\n"
