#!al
function F(x) {
  if x < 0 {
    return 0
  }
  return x
}
assert(F(-5) == 0)
assert(F(5) == 5)
<: "PASS: §5.4.2 early return\n"
