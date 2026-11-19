#!al
# Cooperative scheduling between two coroutines
function Loop(n) {
  i = 0
  while i < n {
    i = i + 1
  }
  return i
}
c1 = co Loop(500)
c2 = co Loop(500)
assert(c1.result == 500 && c2.result == 500)
<: "PASS: coroutine scheduling\n"
