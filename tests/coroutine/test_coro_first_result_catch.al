#!al
# Positive pins: exception propagation to the .result waiter (SPEC 13.6).
# A fail-fast coroutine (main reaches .result before any slice boundary)
# surfaces its exception as a catchable RuntimeError at .result, and main
# continues normally afterwards.

function Boom() {
    throw "kaboom"
}

c = co Boom()
caught = false
try {
    r = c.result
    print("unreachable: " + str(r))
} catch e {
    caught = true
    assert(type(e).name == "RuntimeError", "propagated exception is a RuntimeError, got " + type(e).name)
    assert(e.message == "unhandled exception in coroutine: kaboom",
           "propagated message, got: " + e.message)
}
assert(caught, "coroutine exception must be catchable at .result")
assert(c.state == "done", "faulted coroutine is done")
assert(c.done == true, "faulted coroutine done flag")

# interpreter still healthy afterwards
function Ok(n) {
    return n + 1
}
c2 = co Ok(41)
assert(c2.result == 42, "subsequent coroutines work after catching a fault")

# throw inside a nested function inside the coroutine keeps attribution
function Deep() {
    throw "deep-fault"
}
function Wrapper() {
    return Deep()
}
c3 = co Wrapper()
caught3 = false
try {
    c3.result
    print("unreachable 3")
} catch e3 {
    caught3 = true
    assert(e3.message == "unhandled exception in coroutine: deep-fault",
           "nested-fn fault message, got: " + e3.message)
}
assert(caught3, "fault from a nested function propagates")

<: "PASS: coroutine exception propagation"
