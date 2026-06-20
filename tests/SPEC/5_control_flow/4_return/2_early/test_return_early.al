#!al
function f(x) {
  if x < 0 {
    return 0
  }
  return x
}
assert(f(-5) == 0)
assert(f(5) == 5)
<: "PASS: §5.4.2 early return\n"
