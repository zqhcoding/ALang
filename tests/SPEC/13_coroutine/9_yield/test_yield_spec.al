#!al
# SPEC §13.8: yield — voluntarily yield control to scheduler
# The 'yield' keyword causes the current coroutine to yield its time slice.

function loop(n) {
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
c1 = co loop(30)
c2 = co loop(30)
r1 = c1.result
r2 = c2.result
assert(r1 == 30)
assert(r2 == 30)

<: "yield spec OK"
