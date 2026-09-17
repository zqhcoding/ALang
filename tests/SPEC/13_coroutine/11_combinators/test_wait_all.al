# SPEC 13.2.5 waitAll(list[, timeoutMs]): waits every coroutine, returns the
# results in input order; a faulted target rethrows its catchable fault;
# expiry throws TimeoutError and never cancels the targets.
# Yield-based coros (no sleeps): deterministic under any pump timing.
function Mk(v, n) {
  for i : range(n) {
    yield
  }
  return v
}

r = waitAll([co Mk(1, 0), co Mk(2, 3), co Mk(3, 0)])
assert(r.len == 3, "result count: " + str(r.len))
assert(r[0] == 1 && r[1] == 2 && r[2] == 3, "results in input order: " + str(r))

r2 = waitAll([])
assert(r2.len == 0, "empty list returns empty list")

function Boom() {
  yield
  throw "kaboom"
}
caught = false
try {
  waitAll([co Boom()])
} catch e {
  caught = true
  assert(e.message.contains("kaboom"), "fault message: " + e.message)
}
assert(caught, "faulted target rethrows")

slow = co Mk(9, 100000)
caught2 = false
try {
  waitAll([slow], 10)
} catch e {
  caught2 = true
  assert(type(e).name == "TimeoutError", "timeout class: " + type(e).name)
}
assert(caught2, "expiry throws TimeoutError")
assert(slow.state != "done", "timeout never cancels the target")
