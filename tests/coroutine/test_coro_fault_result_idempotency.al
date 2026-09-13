#!al
# Guard: faulted-coroutine result visibility, part 1 -- idempotency.
# The FIRST .result access on a faulted coroutine rethrows a catchable
# RuntimeError ("unhandled exception in coroutine: ..."). The SECOND access
# must behave the same; today it returns the raw stored exception value
# instead of rethrowing. See reviews/issues/ for the matching entry.

function Boom() {
    throw "kaboom"
}

c = co Boom()
# fail-fast: main reaches .result before the coroutine gets a slice, so the
# exception routes to the waiter instead of killing the process
assert(c.done == false, ".done is false before completion")
caught1 = false
try {
    r1 = c.result
    print("unreachable: " + str(r1))
} catch e1 {
    caught1 = true
    assert(type(e1).name == "RuntimeError", "first .result rethrows RuntimeError, got " + type(e1).name)
    assert(e1.message == "unhandled exception in coroutine: kaboom",
           "first .result message, got: " + e1.message)
}
assert(caught1, "first .result access must rethrow")

assert(c.state == "done", "faulted coroutine reports done, got " + c.state)
assert(c.done == true, "faulted coroutine done flag")

caught2 = false
try {
    r2 = c.result
    print("unreachable 2: " + str(r2))
} catch e2 {
    caught2 = true
}
assert(caught2, "second .result access must rethrow like the first, not return the raw exception value")

<: "PASS: faulted coroutine result idempotency"
