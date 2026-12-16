#!al
# The raw-value call chain (throw "str" / 42 / container) is recorded on the
# catching COROUTINE: traceback(e) resolves it inside that coroutine at any
# later point, including after the coroutine yielded in between (the
# scheduler may resume it on a different worker thread, which the suite's
# forced-parallel and stress rounds exercise); another coroutine has its own
# record, so the same value has no chain there until it catches one.

import time

failCount = {"n": 0}
function Check(name, cond) {
    if !cond {
        failCount["n"] = failCount["n"] + 1
        print("FAIL: " + name)
    }
}

# ---- a coroutine catches a raw value, yields, then reads the chain: the
#      record lives on the coroutine frame, not on an executor
h = co (function() {
    caught = void
    tb = ""
    try {
        throw "co failure"
    } catch e {
        caught = e
    }
    # Yield the worker: under AL_CO_MAXPROCS > 1 the resume may run on
    # another thread; the chain must still resolve here.
    time.sleep(0.05)
    tb = traceback(caught)
    return tb != "" && tb.contains("Stack trace (most recent call first):")
})()
Check("the chain resolves in the catching coroutine after a yield", h.wait(5000) == true)

# ---- another coroutine has its own (empty) record for the same value
h2 = co (function() {
    tb = traceback("co failure")
    time.sleep(0.05)
    return tb
})()
Check("a coroutine that did not catch the value has no chain", h2.wait(5000) == "")

# ---- a coroutine that catches its own raw value resolves it
h3 = co (function() {
    try {
        throw "own failure"
    } catch e {
        void
    }
    time.sleep(0.05)
    return traceback("own failure").contains("Stack trace")
})()
Check("a coroutine's own raw catch resolves its chain", h3.wait(5000) == true)

# ---- the main coroutine's record is independent of the child's
try {
    throw "main failure"
} catch mainE {
    void
}
Check("the main coroutine keeps its own chain", traceback("main failure").contains("Stack trace"))
Check("the child coroutine's value has no chain in the main coroutine",
      traceback("own failure") == "")

if failCount["n"] == 0 {
    print("PASS traceback coroutine scope")
} else {
    print("traceback coroutine scope: " + str(failCount["n"]) + " failures")
    assert(false)
}
