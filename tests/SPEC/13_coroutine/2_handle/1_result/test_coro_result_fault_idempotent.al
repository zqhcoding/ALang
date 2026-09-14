#!al
# SPEC 13.2.1: faulted coroutine .result rethrows idempotently -- every access
# is catchable and carries the same RuntimeError; the raw exception value is
# never returned as a result.
function Boom() {
  throw "kaboom"
}
c = co Boom()
caught = false
try {
  r1 = c.result
} catch e {
  caught = true
  assert(type(e).name == "RuntimeError", "first access class: " + type(e).name)
  assert(e.message == "unhandled exception in coroutine: kaboom", "first access msg: " + e.message)
}
assert(caught, "first .result must rethrow")
assert(c.state == "done", "faulted coroutine reports done")

caught = false
try {
  r2 = c.result
} catch e {
  caught = true
  assert(type(e).name == "RuntimeError", "second access class: " + type(e).name)
  assert(e.message == "unhandled exception in coroutine: kaboom", "second access msg: " + e.message)
}
assert(caught, "second .result must rethrow like the first")
<: "PASS: SPEC 13.2.1 faulted .result idempotent rethrow"
