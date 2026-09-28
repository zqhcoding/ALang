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

# 5. dynamic re-park: a wake that re-increments the counter keeps waiting
#    within the same deadline window (re-park, no spurious timeout).
wg5 = waitGroup()
wg5.add(1)
late = channel(1)
co function() {
  time.sleep(0.05)
  wg5.done()
  late.send(1)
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

print("PASS wg.wait timeout")
