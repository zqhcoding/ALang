#!al
# Test .state attribute on coroutine handles

function Quick() {
  return 42
}

function Slow() {
  i = 0
  while i < 1000 {
    if i % 50 == 0 { yield }
    i = i + 1
  }
  return i
}

# Coroutine that completes immediately (before .result)
c = co Quick()
assert(c.done == false || c.state == "ready" || c.state == "running")
r = c.result
assert(c.done == true)
assert(c.state == "done")

# Coroutine that we can observe in intermediate states
c2 = co Slow()
# At this point c2 might be ready, running, or suspended
s = c2.state
assert(s == "ready" || s == "running" || s == "suspended")
# Wait for it to complete
r2 = c2.result
assert(c2.state == "done")
assert(r2 == 1000)

# .state on a newly created coroutine (should be "ready")
function Empty() {}
c3 = co Empty()
assert(c3.state == "ready" || c3.state == "running")
r3 = c3.result
assert(c3.state == "done")

<: "state OK"
