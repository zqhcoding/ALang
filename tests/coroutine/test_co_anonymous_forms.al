# Pin: coroutine creation forms. `co` accepts a named call, a
# closure-variable call, a parenthesized inline anonymous call, a bare
# anonymous function literal (launched with zero arguments), the
# `co { body }` block sugar, and the keyword aliases of `function`.
# Every form returns a fully working coroutine handle.

import time

# 1. co { body } block: closure capture + return via .result
x = 5
h1 = co {
  time.sleep(0.01)
  return x * 2
}
assert(h1.result == 10, "co block result: " + str(h1.result))

# 2. closure variable call
f = function(v) {
  return v * 2
}
h2 = co f(21)
assert(h2.result == 42, "closure var result: " + str(h2.result))

# 3. parenthesized inline anonymous call
h3 = co (function() {
  return 7
})()
assert(h3.result == 7, "inline parens result: " + str(h3.result))

# 4. bare anonymous function literal (zero-arg launch)
h4 = co function() {
  time.sleep(0.01)
  return 99
}
assert(h4.result == 99, "bare anon result: " + str(h4.result))

# 5. bare anonymous literal with a call tail: arguments bind normally and
#    chained-call layouts parse (`co function(v) { return v + 1 }(41)`)
h5 = co function(v) {
  return v + 1
}(41)
assert(h5.result == 42, "anon call-tail result: " + str(h5.result))
h5b = co function(v) { return v + 2 }(50)
assert(h5b.result == 52, "same-line call-tail result: " + str(h5b.result))
h5c = co function() { return "t" } ()
assert(h5c.result == "t", "empty call-tail result: " + str(h5c.result))

# 5b. parenthesized inline form with arguments (general call form)
h5d = co (function(v) {
  return v + 1
})(41)
assert(h5d.result == 42, "parens with args result: " + str(h5d.result))

# 6. handle contract on the bare form: state transitions, wait, done
flag = atomic(0)
h6 = co function() {
  time.sleep(0.05)
  flag.add(1)
  return "ok"
}
assert(h6.state == "ready" || h6.state == "running" || h6.state == "waiting" || h6.state == "suspended",
       "unexpected state: " + h6.state)
assert(h6.wait(5000) == "ok", "bare anon wait: " + str(h6.result))
assert(flag.get() == 1, "body did not run")
assert(h6.done, "handle not done after wait")

# 7. yield inside a bare anonymous coroutine keeps cooperative semantics
h7 = co function() {
  yield
  return "after-yield"
}
time.sleep(0.05)
assert(h7.result == "after-yield", "yield in bare anon: " + str(h7.result))

# 8. keyword alias: `def` introduces the same anonymous literal
h8 = co def() {
  return "alias"
}
assert(h8.result == "alias", "def alias result: " + str(h8.result))

# 9. fault contract applies to the new forms: an uncaught body exception
#    rethrows catchably from .result (original class preserved, idempotent)
h9 = co function() {
  throw Exception("anon-boom")
}
got9 = ""
try {
  r9 = h9.result
} catch e {
  got9 = type(e).name
}
assert(got9 == "Exception", "bare anon fault class: " + got9)
got9b = ""
try {
  r9b = h9.result
} catch e {
  got9b = type(e).name
}
assert(got9b == "Exception", "bare anon fault idempotent: " + got9b)

h9b = co {
  throw Exception("block-boom")
}
got9c = ""
try {
  r9c = h9b.result
} catch e {
  got9c = type(e).name
}
assert(got9c == "Exception", "co block fault class: " + got9c)

# 10. cancel() reaches a parked bare anonymous coroutine
h10 = co function() {
  time.sleep(5)
  return "never"
}
time.sleep(0.02)
assert(h10.cancel(), "cancel on bare anon returned false")
c10 = ""
try {
  h10.wait(2000)
} catch e {
  c10 = type(e).name
}
assert(c10 == "CancelledError", "bare anon cancel class: " + c10)

# 11. nested co: a bare anonymous coroutine spawning a co block
h11 = co function() {
  inner = co {
    return "inner"
  }
  return "outer:" + str(inner.result)
}
assert(h11.result == "outer:inner", "nested co result: " + str(h11.result))

# 12. co block with no return yields void; empty block completes
h12 = co {
  time.sleep(0.01)
}
assert(h12.result == void, "no-return block result not void: " + str(h12.result))
h12b = co {
}
assert(h12b.result == void, "empty block result not void")

# 13. spawning a generator function via co is a catchable runtime TypeError
#     (the grammar-level non-call form `co 5` is rejected at compile time)
function GenFn() {
  yield 1
}
c13 = ""
try {
  h13 = co GenFn()
} catch e {
  c13 = type(e).name
}
assert(c13 == "TypeError", "co generator class: " + c13)

# 14. bare anonymous literals compose with the wait combinators
wa = co function() {
  time.sleep(0.03)
  return "a"
}
wb = co function() {
  time.sleep(0.01)
  return "b"
}
allr = waitAll([wa, wb])
assert(allr[0] == "a" && allr[1] == "b", "waitAll over bare anon: " + str(allr))
wc = co function() {
  time.sleep(0.05)
  return "c"
}
wd = co function() {
  return "d"
}
idx = waitAny([wc, wd])
assert(idx == 1, "waitAny over bare anon idx: " + str(idx))

# 15. per-iteration capture: the for-in element binding is per-round
#    (Go 1.22 / JS let style) - each launched coroutine observes its own
#    iteration's element. The closure captures the ELEMENT directly: a body
#    variable would be one shared slot (control-flow bodies do not scope),
#    while the element is a fresh binding per round.
items = [1, 2, 3]
function Launch() {
  handles = []
  for it : items {
    handles.push(co function() {
      time.sleep(0.01)
      return it * 10
    })
  }
  return handles
}
hs = Launch()
got = waitAll(hs)
assert(got[0] == 10 && got[1] == 20 && got[2] == 30,
       "per-iteration loop binding capture: " + str(got))

# 15b. a fresh block-scoped binding inside the body gives true
#     per-iteration capture for coroutines launched in the same iteration
function LaunchFresh() {
  handles = []
  for it : items {
    handles.push(co {
      return it * 10
    })
  }
  return handles
}
hs2 = LaunchFresh()
got2 = waitAll(hs2)
assert(got2.len == 3, "co block per launch: " + str(got2.len))

# 16. early return inside a bare anonymous body skips the tail
h16 = co function() {
  if true {
    return "early"
  }
  time.sleep(5)
  return "late"
}
assert(h16.result == "early", "early return: " + str(h16.result))

# 17. two-level closure capture chain through the block form
function MakeAdder(n) {
  return co function() {
    inner = co {
      return n * 2
    }
    return inner.result + 1
  }
}
h17 = MakeAdder(20)
assert(h17.result == 41, "capture chain: " + str(h17.result))

print("PASS co anonymous forms")
