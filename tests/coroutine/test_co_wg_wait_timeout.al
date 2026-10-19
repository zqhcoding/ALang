# Pin: wg.wait([timeoutMs]) blocks until the counter reaches zero or the
# deadline expires with a catchable TimeoutError (SPEC 13.10). The timer
# wake must not corrupt the waiter state, wait(0) is a non-blocking probe,
# and argument validation matches the other timeout forms.

import time

# 1. timeout expiry: TimeoutError, delivered at the deadline.
wg = waitGroup()
wg.add(1)
t0 = time.monotonic()
try {
  wg.wait(300)
  assert(false, "expired wait must throw")
} catch e {
  assert(type(e).name == "TimeoutError", "expiry class: " + type(e).name)
}
elapsed = (time.monotonic() - t0) * 1000
assert(elapsed >= 250, "timeout fired early: " + str(elapsed))
assert(elapsed < 2500, "timeout fired late: " + str(elapsed))

# 2. woken before the deadline: returns normally, no TimeoutError.
wg2 = waitGroup()
wg2.add(1)
co function() {
  time.sleep(0.05)
  wg2.done()
}
wg2.wait(5000)

# 3. wait(0) is a non-blocking probe.
wg3 = waitGroup()
wg3.wait(0)
wg3.add(2)
try {
  wg3.wait(0)
  assert(false, "wait(0) with counter>0 must throw")
} catch e {
  assert(type(e).name == "TimeoutError", "wait(0) class: " + type(e).name)
}

# 4. after a timeout expiry the waiter state stays consistent: a later
#    done() still releases a fresh wait (no double-parked entry).
wg4 = waitGroup()
wg4.add(1)
try {
  wg4.wait(100)
} catch e {
  assert(type(e).name == "TimeoutError", "pre-expiry class: " + type(e).name)
}
co function() {
  time.sleep(0.02)
  wg4.done()
}
wg4.wait(3000)
wg4.wait()

# 5. the deadline window holds: wait(5000) returns only when the waker
#    completes (no spurious timeout), and the waker's pre-done work is
#    visible to the woken waiter. The send must precede done(): waking
#    the waiter enqueues it, and stress scheduling may preempt the waker
#    right at the wake, so a post-done send would race the waiter's
#    tryRecv - a send that already landed when wait() returns is the
#    only ordering the language guarantees.
wg5 = waitGroup()
wg5.add(1)
late = channel(1)
co function() {
  time.sleep(0.05)
  late.send(1)
  wg5.done()
}
wg5.wait(5000)
assert(late.tryRecv()[1], "re-park wake lost")

# 6. argument validation.
wg6 = waitGroup()
try {
  wg6.wait("x")
  assert(false, "non-int timeout accepted")
} catch e {
  assert(type(e).name == "TypeError", "non-int class: " + type(e).name)
}
try {
  wg6.wait(-5)
  assert(false, "negative timeout accepted")
} catch e {
  assert(type(e).name == "ValueError", "negative class: " + type(e).name)
}
try {
  wg6.wait(100, 200)
  assert(false, "two timeouts accepted")
} catch e {
  assert(type(e).name == "TypeError", "arity class: " + type(e).name)
}

# 7. cancelled waiter with an armed timer: the cancel detaches the waiter
#    and the timer must not resurface the coroutine's wait.
wg7 = waitGroup()
wg7.add(1)
h = co function() {
  try {
    wg7.wait(5000)
    return "never"
  } catch e {
    return "caught:" + type(e).name
  }
}
time.sleep(0.05)
assert(h.cancel(), "cancel returned false")
assert(h.wait(3000) == "caught:CancelledError", "cancelled waiter: " + str(h.result))
wg7.done()

# 8. concurrent waiters: one waiter's timeout teardown must not corrupt a
#    sibling waiter still parked on the same waitGroup (timer state and the
#    done() wake list are per-waiter).
wg8 = waitGroup()
wg8.add(1)
outcomes = channel(2)
co function() {
  try {
    wg8.wait(80)
    outcomes.send("A:ok")
  } catch e {
    outcomes.send("A:" + type(e).name)
  }
}
co function() {
  wg8.wait(5000)
  outcomes.send("B:ok")
}
time.sleep(0.25)
rA = outcomes.recv()
assert(rA == "A:TimeoutError", "waiter A expiry: " + rA)
wg8.done()
rB = outcomes.recv()
assert(rB == "B:ok", "waiter B after A teardown: " + rB)

# 9. the waitGroup stays reusable after a concurrent-waiter expiry and
#    repeated wait(0) probes keep throwing while the counter is positive.
wg8.add(1)
co function() {
  time.sleep(0.05)
  wg8.done()
}()
wg8.wait(3000)
wg8.add(2)
probes = 0
for i : range(3) {
  try {
    wg8.wait(0)
  } catch e {
    probes = probes + 1
  }
}
assert(probes == 3, "repeat wait(0) probes: " + str(probes))

print("PASS wg.wait timeout")
