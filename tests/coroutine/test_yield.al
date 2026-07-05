#!al
# Test yield statement: voluntarily yield control to other coroutines

function Worker(id, n) {
  i = 0
  while i < n {
    if i % 10 == 0 {
      yield
    }
    i = i + 1
  }
  return id * 1000 + i
}

# Two workers with same iteration count — yield ensures both progress
c1 = co Worker(1, 50)
c2 = co Worker(2, 50)
r1 = c1.result
r2 = c2.result
assert(r1 == 1050)
assert(r2 == 2050)

# Three workers interleaving
c3 = co Worker(3, 30)
c4 = co Worker(4, 40)
c5 = co Worker(5, 50)
r3 = c3.result
r4 = c4.result
r5 = c5.result
assert(r3 == 3030)
assert(r4 == 4040)
assert(r5 == 5050)

# yield in main coroutine — should not break anything
yield
yield
yield
<: "yield OK"
