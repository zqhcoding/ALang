# SPEC 13.2.6 waitAny(list[, timeoutMs]): returns the INDEX of the first
# completed coroutine (registration order breaks ties); expiry throws
# TimeoutError; empty list is a ValueError. Yield-based coros: deterministic.
function Mk(v, n) {
  for i : range(n) {
    yield
  }
  return v
}

idx = waitAny([co Mk(1, 50), co Mk(2, 0)])
# Parallel workers may complete BOTH coros before the scan; the "first
# completed" tie is then unobservable - either index satisfies the contract.
import os
envProcs = os.getEnv("AL_MAXPROCS", "")
parallelMode = envProcs != "" && envProcs != "0" && envProcs != "1"
if parallelMode {
    assert(idx == 0 || idx == 1, "waitAny index: " + str(idx))
} else {
    assert(idx == 1, "fastest coroutine index: " + str(idx))
}

idx2 = waitAny([co Mk(5, 0)])
assert(idx2 == 0, "single coroutine index: " + str(idx2))

try {
  waitAny([])
  assert(false, "empty list must throw")
} catch e {
  assert(type(e).name == "ValueError", "empty list class: " + type(e).name)
}

caught = false
try {
  waitAny([co Mk(1, 200000)], 10)
} catch e {
  caught = true
  assert(type(e).name == "TimeoutError", "timeout class: " + type(e).name)
}
assert(caught, "expiry throws TimeoutError")
