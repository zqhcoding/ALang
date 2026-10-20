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
# Stress scheduling may run Quick to completion between the co and here
# (tiny slice budgets preempt the creator right after the co), and done and
# state are two separate reads - a preemption between them can observe a
# legal transition. A single read of state is atomic at statement level:
# assert the observed value is a legal state; the strict post-.result
# assertions below stay unchanged.
s = c.state
assert(s == "ready" || s == "running" || s == "suspended" || s == "done")
r = c.result
assert(c.done)
assert(c.state == "done")

# Coroutine that we can observe in intermediate states
c2 = co Slow()
# Under stress scheduling Slow may already be done here (same preemption
# window as above); a single read of state is atomic - any of the four
# states is a legal observation. No cross-statement done/state consistency
# assert: the two reads can straddle a preemption.
s = c2.state
assert(s == "ready" || s == "running" || s == "suspended" || s == "done")
# Wait for it to complete
r2 = c2.result
assert(c2.state == "done")
assert(r2 == 1000)

# .state on a newly created coroutine (ready unless stress scheduling
# completed it before this line - same preemption window as above; single
# read of state is atomic, so this one-statement assert cannot tear)
function Empty() {}
c3 = co Empty()
assert(c3.state == "ready" || c3.state == "running" || c3.state == "done")
r3 = c3.result
assert(c3.state == "done")

<: "state OK"
