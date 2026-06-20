#!al
function fact(n) {
  if n <= 1 {
    return 1
  }
  return n * fact(n - 1)
}
assert(fact(5) == 120)
<: "PASS: §6.4 recursion\n"
