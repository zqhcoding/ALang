import time

# panic/recover: catch skipped, finally runs, recover consumes
function P() {
    try {
        panic("explode")
        <: "NOT REACHED"
    } catch e {
        <: "catch must not run"
    } finally {
        r = recover()
        assert(r == "explode", "recover payload: " + str(r))
    }
    return "survived"
}
assert(P() == "survived", "P return")

# recover with no panic (inside a finally): void
function RecoverVoid() {
    r = "unset"
    try {
        r = "body"
    } finally {
        v = recover()
        assert(type(v).name == "void", "recover without panic: " + type(v).name)
    }
    return r
}
assert(RecoverVoid() == "body", "no-panic recover flow")

# cancel: a spinning coroutine dies at its next dispatch gate
function Spinner() {
    try {
        i = 0
        while true {
            i = i + 1
            if i % 100 == 0 {
                yield
            }
        }
        return "never"
    } catch e {
        return "cancelled-in-coroutine"
    }
}
c = co Spinner()
time.sleep(0.05)
ok = c.cancel()
assert(ok == true, "cancel on running coro returns true")
r = c.wait(5000)
assert(r == "cancelled-in-coroutine", "cancelled coro result: " + str(r))

# cancel on done coro: false
assert(c.cancel() == false, "cancel on done returns false")
<: "PASS wave4"
