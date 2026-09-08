#!al
# SPEC §6.7.1: extern keyword - write to outer variable
function Outer() {
  x = 0
  function Inner() {
    extern x
    x = x + 5
  }
  Inner()
  return x
}
assert(Outer() == 5)
<: "PASS: §6.7 extern keyword\n"
