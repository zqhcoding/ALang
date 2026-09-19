#!al
# co coroutine creation: closure variables, inline anonymous functions and
# the `co { }` block form (block runs as a zero-parameter coroutine capturing
# the enclosing scope through the standard upvalue machinery).

# closure variable
f = function(v) { return v * 2 }
c1 = co f(21)
assert(c1.result == 42, "closure variable co result")

# inline anonymous function
c2 = co (function() { return 7 })()
assert(c2.result == 7, "inline anon function co result")

# co block: closure capture + return value via .result
x = 5
h = co {
    print("block ran, x=" + str(x))
    return x * 2
}
r = h.result
assert(r == 10, "co block result: " + str(r))
assert(h.done, "co block done")

# co block keeps coroutine scheduling semantics: yield suspends
function Drive() {
    inner = co {
        yield
        return "late"
    }
    return inner
}
import os
g = Drive()
parallelMode = os.getEnv("AL_MAXPROCS", "") != "" && os.getEnv("AL_MAXPROCS", "") != "0" && os.getEnv("AL_MAXPROCS", "") != "1"
if !parallelMode {
    # Cooperative single-worker scheduling: the inner coroutine runs exactly
    # up to its yield when main yields, and stays parked until driven.
    assert(g.state != "done", "yielding co block not done before drive")
    yield
    assert(g.state == "suspended", "co block parked at yield, got " + g.state)
    assert(g.result == "late", "co block result after drive")
} else {
    # Parallel scheduling: workers resume yielded coroutines independently,
    # so the parked-at-yield state is an interleaving detail the tests must
    # not pin (SPEC 13 rule). Only the final result is asserted.
    assert(g.result == "late", "co block result after drive (parallel)")
}

# co block + waitAll integration
w = co {
    return "w1"
}
res = waitAll([w])
assert(res[0] == "w1", "co block in waitAll")

<: "PASS: co block"
