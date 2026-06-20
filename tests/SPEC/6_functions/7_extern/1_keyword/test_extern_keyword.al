#!al
function outer() {
  x = 0
  function inner() {
    extern x
    x = x + 5
  }
  inner()
  return x
}
assert(outer() == 5)
<: "PASS: §6.7 extern keyword\n"
