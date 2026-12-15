#!al
# Section 15.2 builtin traceback(e): renders a caught exception's call chain
# in the uncaught-report format. An exception value renders its recorded
# chain; a raw thrown value (throw "str") renders the chain recorded when
# that exception was caught; an unrelated value renders an empty string.

function Inner() {
    return 10 / 0
}

try {
    Inner()
} catch e {
    tb = traceback(e)
    assert(tb.contains("Stack trace (most recent call first):"), "traceback(e) renders the report header")
    assert(tb.contains("at Inner ("), "traceback(e) renders the innermost frame")
    assert(tb == e.traceback(), "traceback(e) matches the e.traceback() method")
}

try {
    throw "raw failure"
} catch e2 {
    tb2 = traceback(e2)
    assert(tb2.contains("Stack trace (most recent call first):"), "a raw thrown value renders the catch-time chain")
    assert(tb2.contains("at <main> ("), "the raw value's chain includes the module frame")
}

assert(traceback(42) == "", "a value that was never thrown renders an empty chain")
assert(traceback("never thrown") == "", "an unrelated string renders an empty chain")

errored = false
try {
    traceback()
} catch e3 {
    errored = true
}
assert(errored, "traceback(e) requires exactly one argument")

<: "PASS traceback builtin"
