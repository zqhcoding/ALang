#!al
# §13.5: Coroutines sharing a module-level variable with extern
counter = 0
function Inc(n) {
  extern counter
  i = 0
  while i < n {
    counter = counter + 1
    i = i + 1
  }
}
c1 = co Inc(100)
c2 = co Inc(200)
c1.result
c2.result
<: counter
assert(counter == 300)
<: "PASS: §13.5 coroutine shared state\n"
