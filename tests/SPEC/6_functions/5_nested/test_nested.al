#!al
function Outer() {
  x = 10
  function Inner() {
    extern x
    x = x + 1
  }
  Inner()
  return x
}
assert(Outer() == 11)
<: "PASS: §6.5 nested function\n"
