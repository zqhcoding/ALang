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

# recover with no panic: void
r = recover()
assert(type(r).name == "void", "recover without panic: " + type(r).name)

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
