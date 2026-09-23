#!al
# Positive pins: nested coroutines (SPEC 13.4) -- co inside a coroutine is
# legal; awaiting the inner handles inside the outer coroutine runs them to
# completion and the outer result is deterministic.

import time

function Inner(n) {
    return n * 2
}

function OuterJob() {
    a = co Inner(11)
    b = co Inner(10)
    return a.result + b.result
}

c = co OuterJob()
r = c.result
assert(r == 42, "nested coroutine result is deterministic, got " + str(r))
assert(c.state == "done", "outer coroutine done")

# nested with plain functions and loops across slice boundaries
function Sum(n) {
    total = 0
    i = 0
    while (i < n) {
        i += 1
        total += i
        if (i % 50 == 0) {
            yield
        }
    }
    return total
}
function Driver() {
    s1 = co Sum(100)
    s2 = co Sum(200)
    return s1.result + s2.result
}
c2 = co Driver()
assert(c2.result == 5050 + 20100, "nested yielding coroutines aggregate correctly")

<: "PASS: nested coroutine determinism"
