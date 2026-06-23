#!al
# SPEC §13.8: 协程状态 — verify .state returns correct strings for each state

# CORO_READY → "ready": coroutine created but not yet run
function empty() { return 42 }
c = co empty()
s = c.state
assert(s == "ready" || s == "running")
r = c.result
assert(c.state == "done")

# CORO_DONE → "done": after result collected
assert(c.done == true)
assert(c.state == "done")

# CORO_SUSPENDED → "suspended": after yield
function slow(n) {
  i = 0
  while i < n {
    if i % 10 == 0 { yield }
    i = i + 1
  }
  return i
}
c2 = co slow(100)
# At this point c2 may be ready, running, or suspended
s2 = c2.state
assert(s2 == "ready" || s2 == "running" || s2 == "suspended")
r2 = c2.result
assert(r2 == 100)
assert(c2.state == "done")

<: "state spec OK"
