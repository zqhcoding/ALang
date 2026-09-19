#!al
# SPEC §13.8: yield — voluntarily yield control to scheduler
# The 'yield' keyword causes the current coroutine to yield its time slice.

function Loop(n) {
  i = 0
  while i < n {
    if i % 10 == 0 { yield }
    i = i + 1
  }
  return i
}

# Yield in main coroutine should not cause errors
yield
yield
yield

# Yield between two coroutines ensures fair scheduling
c1 = co Loop(30)
c2 = co Loop(30)
r1 = c1.result
r2 = c2.result
assert(r1 == 30)
assert(r2 == 30)

# Yield parks the coroutine in "suspended" until the next scheduling round
# (same state as a used-up time slice; §13.9 rule)
function YieldOnce() {
    yield
    return 1
}
cy = co YieldOnce()
yield
# Cooperative single-worker scheduling observes the parked-at-yield state
# deterministically; parallel workers resume yielded coroutines
# independently, so only the final result is asserted there (SPEC 13 rule:
# no interleaving pinning).
import os
envProcs = os.getEnv("AL_MAXPROCS", "")
parallelMode = envProcs != "" && envProcs != "0" && envProcs != "1"
if !parallelMode {
    assert(cy.state == "suspended")
}
assert(cy.result == 1)
assert(cy.state == "done")

<: "yield spec OK"
