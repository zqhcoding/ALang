#!al
# SPEC 13.9.1: generator functions (`yield expr` with a value)
# Calling a generator function returns a generator object; the body is driven
# step-by-step via next()/for-in/iter(). Bare `yield` stays the cooperative
# coroutine yield and must NOT create a generator.

import time

function CountTo(n) {
  for i : range(n) {
    yield i
  }
  return "done"
}

# Step-by-step next(); values come out in order
g = CountTo(3)
assert(g.next() == 0, "first yielded value")
assert(g.next() == 1, "second yielded value")
assert(g.next() == 2, "third yielded value")

# Exhaustion throws StopIteration carrying the return value
sawStop = false
try {
  g.next()
} catch e {
  assert(type(e).name == "StopIteration", "exhaustion class: " + type(e).name)
  assert(str(e).contains("done"), "StopIteration carries the return value")
  sawStop = true
}
assert(sawStop, "next() past exhaustion must throw")

# for-in consumes the generator object directly
sum = 0
for v : CountTo(5) {
  sum = sum + v
}
assert(sum == 10, "for-in sum over generator")

# iter(gen) integrates with the iterator combinators
sum = 0
for v : iter(CountTo(4)) {
  sum = sum + v
}
assert(sum == 6, "for-in sum over iter(gen)")

doubled = []
for v : map(function(x) { return x * 2 }, iter(CountTo(4))) {
  doubled.append(v)
}
assert(doubled.len == 4 && doubled[3] == 6, "map over iter(gen)")

# next() intrinsic works on generator objects
g2 = CountTo(2)
assert(next(g2) == 0, "intrinsic next()")

# Parameters bind at call time
function StepFrom(start) {
  yield start
  yield start + 1
}
gs = StepFrom(100)
assert(gs.next() == 100 && gs.next() == 101, "parameter binding")

# co cannot start a generator
coRejected = false
try {
  co CountTo(3)
} catch e {
  assert(type(e).name == "TypeError", "co rejection class")
  coRejected = true
}
assert(coRejected, "co on a generator must be rejected")

# Bare `yield` keeps coroutine semantics: runs directly, no generator object
function Coop() {
  yield
  return 42
}
assert(Coop() == 42, "bare yield stays a cooperative yield")

# A generator body may block; next() drives through the event loop
function Slow() {
  time.sleep(0.02)
  yield "a"
  time.sleep(0.02)
  yield "b"
  return "slow-done"
}
slow = Slow()
assert(slow.next() == "a", "blocking body first step")
assert(slow.next() == "b", "blocking body second step")
try {
  slow.next()
  assert(false, "blocking body exhaustion must throw")
} catch e {
  assert(type(e).name == "StopIteration", "blocking body exhaustion class")
  assert(str(e).contains("slow-done"), "blocking body return value carried")
}

<: "PASS: generator spec"
