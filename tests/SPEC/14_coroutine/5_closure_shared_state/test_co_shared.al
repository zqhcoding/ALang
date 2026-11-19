#!al
# Coroutines sharing a module-level variable with extern
# Note: concurrent read-modify-write is non-atomic (see the module-level variable caveat).
# This test uses sequential coroutines (c1 completes before c2 starts) to
# demonstrate that coroutines CAN access shared module-level variables.
# A concurrent variant asserting counter == 300 under true parallelism
# belongs with the atomic/critical-section primitives work.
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
c1.result           # wait for c1 to finish before starting c2 (sequential)
c2 = co Inc(200)
c2.result
assert(counter == 300)
<: "PASS: coroutine shared state\n"
