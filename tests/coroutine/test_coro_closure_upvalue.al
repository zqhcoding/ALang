#!al
# Positive pins: coroutine x closure upvalue interaction (SPEC 13.5).
# A coroutine writes a function-level upvalue through extern; after .result,
# another closure over the same cell (running in main) observes the write.
# A coroutine suspended at yield keeps its open upvalue alive across slices.
# The suspended state is observed with the deterministic main-yield dance.

function MakeCounter() {
    n = 0
    function Bump(by) {
        extern n
        n = n + by
        return n
    }
    function Get() {
        return n
    }
    return [Bump, Get]
}

pair = MakeCounter()
bump = pair[0]
get = pair[1]

c = co bump(5)
r = c.result
assert(r == 5, "coroutine returns the upvalue-backed value, got " + str(r))
assert(get() == 5, "main-side closure sees the coroutine's upvalue write")

# two coroutines serially accumulate on the same upvalue
c2 = co bump(7)
assert(c2.result == 12, "second coroutine continues from the shared cell")
assert(get() == 12, "main observes the accumulated value")

# coroutine suspends with an open upvalue mid-flight, then completes
function MakeSlow() {
    m = 0
    function SlowBump(by) {
        extern m
        m = m + by
        yield
        m = m + by
        return m
    }
    function SlowGet() {
        return m
    }
    return [SlowBump, SlowGet]
}
slowPair = MakeSlow()
slowBump = slowPair[0]
slowGet = slowPair[1]

c3 = co slowBump(10)
# deterministic hand-off: the worker writes m=10 then parks at its yield
import os
envProcs = os.getEnv("AL_MAXPROCS", "")
parallelMode = envProcs != "" && envProcs != "0" && envProcs != "1"
yield
if !parallelMode {
    assert(c3.state == "suspended", "suspended mid-flight with open upvalue, got " + c3.state)
}
r3 = c3.result
assert(r3 == 20, "upvalue writes before and after the yield accumulate, got " + str(r3))
assert(slowGet() == 20, "main-side closure observes the coroutine's mid-flight writes")

<: "PASS: coroutine closure upvalue"
