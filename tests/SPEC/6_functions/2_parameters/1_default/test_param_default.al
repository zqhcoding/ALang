#!al
function f(x = 10) {
  return x
}
assert(f() == 10)
assert(f(5) == 5)
<: "PASS: §6.2.1 default parameter\n"
