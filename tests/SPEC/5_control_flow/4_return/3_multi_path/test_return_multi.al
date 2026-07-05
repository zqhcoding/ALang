#!al
function F(x) {
  if x > 0 {
    return 1
  } elif x < 0 {
    return -1
  } else {
    return 0
  }
}
assert(F(5) == 1)
assert(F(-3) == -1)
assert(F(0) == 0)
<: "PASS: §5.4.3 multi return path\n"
