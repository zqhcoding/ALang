#!al
function outer() {
  x = 10
  function inner() {
    extern x
    x = x + 1
  }
  inner()
  return x
}
assert(outer() == 11)
<: "PASS: §6.5 nested function\n"
