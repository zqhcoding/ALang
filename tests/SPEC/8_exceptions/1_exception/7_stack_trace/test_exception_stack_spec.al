#!al
import time

# Section 8.1.7: a caught exception carries its own ALang call stack.
# e.stack is a list of per-frame dicts (codeName, filename, lineno),
# innermost first; e.traceback() renders the chain in the uncaught-report
# format; a bare rethrow keeps the first recorded chain; a coroutine or
# generator fault re-raised at the observation point carries the faulting
# body's frames; dir(e) lists the attribute surface.

function Inner() {
    return 10 / 0
}
function Outer() {
    return Inner()
}
try {
    Outer()
} catch e {
    assert(type(e).name == "ZeroDivisionError", "a VM error is caught as its class")
    assert(len(e.stack) >= 3, "every live frame is recorded, got " + str(len(e.stack)))
    assert(e.stack[0]["codeName"] == "Inner", "the innermost frame is the throwing function, got " +
            str(e.stack[0]["codeName"]))
    assert(e.stack[1]["codeName"] == "Outer", "the caller frame follows")
    assert(e.stack[len(e.stack) - 1]["codeName"] == "<main>", "module frames render as <main>")
    assert(type(e.stack[0]["filename"]).name == "str" && str(e.stack[0]["filename"]) != "", "each frame names its file")
    assert(e.stack[0]["lineno"] > 0, "the frame line is positive")
    tb = e.traceback()
    assert(tb.contains("Stack trace (most recent call first):"), "traceback() renders the report header")
    assert(tb.contains("at Inner ("), "traceback() renders the innermost frame")
    assert(tb == traceback(e), "traceback(e) matches e.traceback()")
}

try {
    throw Exception("constructed failure")
} catch e2 {
    assert(len(e2.stack) >= 1 && e2.stack[0]["codeName"] == "<main>",
           "a constructed instance records the throw site, got " + str(e2.stack[0]["codeName"]))
}

try {
    try {
        Inner()
    } catch inner {
        throw
    }
} catch outer {
    assert(outer.stack[0]["codeName"] == "Inner", "a bare rethrow keeps the original innermost frame")
}

function Boom() {
    return 10 / 0
}
h = co Boom()
try {
    _ = h.wait(2000)
} catch e3 {
    assert(len(e3.stack) >= 2 && e3.stack[0]["codeName"] == "Boom",
           "a coroutine fault carries the faulting body's frames, got " + str(e3.stack[0]["codeName"]))
}

function Gen() {
    yield 1
    return 10 / 0
}
g = Gen()
_ = next(g)
try {
    _ = next(g)
} catch e4 {
    assert(len(e4.stack) >= 2 && e4.stack[0]["codeName"] == "Gen",
           "a generator fault carries the body's frames, got " + str(e4.stack[0]["codeName"]))
}

try {
    Inner()
} catch e5 {
    names = dir(e5)
    assert(names.contains("message") && names.contains("stack") && names.contains("className"),
           "dir(e) lists the metadata attributes, got " + str(names))
    assert(!names.contains("errno"), "dir(e) omits extension attributes the exception does not carry")
}

# A raw thrown value's chain is recorded on the catching coroutine and
# resolves there at any later point; the same literal is one object, a
# different literal has no chain, ints match by value.
try {
    throw "spec raw failure"
} catch e6 {
    assert(traceback(e6).contains("Stack trace (most recent call first):"),
           "a raw throw records the catch-time chain")
}
assert(traceback("spec raw failure").contains("Stack trace (most recent call first):"),
       "the raw value's chain persists after the catch block")
assert(traceback("spec other text") == "", "a different literal has no chain")
try {
    throw 410
} catch e7 {
    assert(traceback(410).contains("Stack trace"), "an int matches by value")
}
assert(traceback(411) == "", "a different int has no chain")

h = co (function() {
    tb = void
    try {
        throw "co spec failure"
    } catch e8 {
        void
    }
    time.sleep(0.05)
    tb = traceback("co spec failure").contains("Stack trace")
    other = traceback("spec raw failure") == ""
    return tb && other
})()
assert(h.wait(5000) == true, "a coroutine resolves its own raw chain and not another coroutine's")

<: "PASS 8.1.7 exception stack"
