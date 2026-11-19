#!al
# extern keyword - write to outer variable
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
<: "PASS: extern keyword\n"
