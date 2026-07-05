#!al
function Fact(n) {
  if n <= 1 {
    return 1
  }
  return n * Fact(n - 1)
}
assert(Fact(5) == 120)
<: "PASS: §6.4 recursion\n"
