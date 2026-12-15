#!al
# The call stack of a caught exception: e.stack is a list of per-frame dicts
# (codeName, filename, lineno), innermost first, and e.traceback() renders
# the same chain in the uncaught-report format. The chain is captured when
# the exception first reaches a handler search, before the frames are
# popped; a rethrow keeps the original chain.

failCount = {"n": 0}
function Check(name, cond) {
    if !cond {
        failCount["n"] = failCount["n"] + 1
        print("FAIL: " + name)
    }
}

# ---- a VM error raised two calls deep
function Inner() {
    return 10 / 0
}
function Outer() {
    return Inner()
}
try {
    Outer()
} catch e {
    Check("the caught value is an exception", type(e).name == "ZeroDivisionError")
    Check("every live frame is recorded", len(e.stack) >= 3)
    Check("the innermost frame is the throwing function", e.stack[0]["codeName"] == "Inner")
    Check("the caller frame follows", e.stack[1]["codeName"] == "Outer")
    Check("module frames render as <main>", e.stack[len(e.stack) - 1]["codeName"] == "<main>")
    Check("each frame names its file", str(e.stack[0]["filename"]).endsWith("test_exception_stack_caught.al"))
    Check("the frame line is positive", e.stack[0]["lineno"] > 0 && type(e.stack[0]["lineno"]).name == "int")
    tb = e.traceback()
    Check("traceback() renders the report header", tb.contains("Stack trace (most recent call first):"))
    Check("traceback() renders the innermost frame", tb.contains("at Inner ("))
    Check("traceback() renders the caller frame", tb.contains("at Outer ("))
    Check("traceback() renders the module frame", tb.contains("at <main> ("))
}

# ---- a user-constructed exception instance carries the throw site's chain
try {
    throw Exception("custom failure")
} catch e2 {
    Check("a constructed exception records the throw site", len(e2.stack) >= 1)
    Check("the constructed throw happens in the module frame",
          e2.stack[0]["codeName"] == "<main>" && e2.stack[0]["lineno"] > 0)
}

# ---- a typed constructor call raised two calls deep
function DeepThrow() {
    throw ValueError("bad value")
}
function Wrapper() {
    return DeepThrow()
}
try {
    Wrapper()
} catch e3 {
    Check("a typed instance thrown in a function records its frames",
          len(e3.stack) >= 3 && e3.stack[0]["codeName"] == "DeepThrow" && e3.stack[1]["codeName"] == "Wrapper")
}

# ---- a rethrow keeps the original chain
try {
    try {
        Inner()
    } catch inner {
        throw
    }
} catch outer {
    Check("a bare rethrow keeps the original innermost frame",
          outer.stack[0]["codeName"] == "Inner")
    Check("a bare rethrow keeps the original depth", len(outer.stack) >= 2)
}

# ---- the stack attribute is a fresh list each read and safe to consume
try {
    Inner()
} catch e4 {
    fs1 = e4.stack
    fs2 = e4.stack
    Check("the stack attribute is stable across reads", len(fs1) == len(fs2) && fs1[0]["codeName"] == fs2[0]["codeName"])
    Check("the frames are usable as values", str(fs1[0]["codeName"]) == "Inner")
}

# ---- AL_STACKTRACE only governs the uncaught report; e.stack is unaffected
Check("the stack attribute exists on caught exceptions", hasattr(ZeroDivisionError("x"), "stack"))

if failCount["n"] == 0 {
    print("caught exception stack: PASS")
} else {
    print("caught exception stack: " + str(failCount["n"]) + " failures")
    assert(false)
}
