#!al
function f(x) {
  if x > 0 {
    return 1
  } elif x < 0 {
    return -1
  } else {
    return 0
  }
}
assert(f(5) == 1)
assert(f(-3) == -1)
assert(f(0) == 0)
<: "PASS: §5.4.3 multi return path\n"
