# Pin: the unified coroutine fault catch contract (SPEC 13.2.1). Observing
# a faulted coroutine via .result, waitAll or waitAny delivers a catchable
# error whose message carries the "unhandled exception in coroutine:" prefix
# and the original throw position, and whose class is the ORIGINAL throw
# class preserved through the observation rethrow (SPEC 22.8) - in BOTH
# runtimes (13.14 transparency). waitAny does NOT intercept faults: it
# returns the index of the first-completed target (13.2.6) and the fault
# surfaces at .result.
# Verified identical under AL_CO_MAXPROCS=1 and default parallel scheduling.

import time

res = channel(8)
function Boom() {
  throw Exception("boom")
}

# 1. coroutine-observes-coroutine: original class preserved through the wrap.
function CoroObs() {
  h = co Boom()
  try {
    r = h.result
  } catch e {
    res.send(type(e).name + "|" + e.message)
    return
  }
  res.send("no-throw")
}
co CoroObs()
got = res.recv()
assert(got.startsWith("Exception|"), "coro-obs class: " + got)
assert(got.find("unhandled exception in coroutine: ") != -1, "coro-obs prefix: " + got)
assert(got.find("boom") != -1, "coro-obs original message: " + got)

# 2. waitAll rethrows the first fault catchably.
a = co Boom()
b = co Boom()
try {
  waitAll([a, b])
  assert(false, "waitAll must rethrow")
} catch e {
  assert(type(e).name == "Exception", "waitAll class: " + type(e).name)
  assert(e.message.find("unhandled exception in coroutine: ") != -1, "waitAll prefix")
}
# Drain both handles: every fault this test observes must be consumed so
# the deferred unobserved-fatal accounting stays clean for this file.
try {
  a.result
} catch e2 {
}
try {
  b.result
} catch e2 {
}

# 3. waitAny does not intercept: index of the completed (faulted) target.
c = co Boom()
time.sleep(0.05)
idx = waitAny([c])
assert(idx == 0, "waitAny index: " + str(idx))
got3 = ""
try {
  c.result
} catch e {
  got3 = type(e).name
}
assert(got3 == "Exception", "post-waitAny .result class: " + got3)

# 4. main observes: same wrap.
h = co Boom()
try {
  h.result
  assert(false, "main obs must throw")
} catch e {
  assert(type(e).name == "Exception", "main-obs class: " + type(e).name)
  assert(e.message.find("unhandled exception in coroutine: ") != -1, "main-obs prefix")
  assert(e.message.find("boom") != -1, "main-obs message")
}

print("PASS unified fault catch contract")
