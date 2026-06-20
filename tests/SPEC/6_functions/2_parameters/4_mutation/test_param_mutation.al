#!al
function f(x) {
  x = x + 1
  return x
}
assert(f(5) == 6)
<: "PASS: §6.2.4 param mutation\n"
