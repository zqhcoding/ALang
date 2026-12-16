#!al
# The traceback builtin and the exception reflection surface:
# - traceback(e) returns the caught exception's call chain rendered in the
#   uncaught-report format; for a raw thrown value (throw "str") it returns
#   the chain recorded when that value's exception was caught;
# - dir(e) lists the exception's attribute names plus the typed extension
#   attributes;
# - hasattr(e, name) and getattr(e, name[, default]) read the same surface.

failCount = {"n": 0}
function Check(name, cond) {
    if !cond {
        failCount["n"] = failCount["n"] + 1
        print("FAIL: " + name)
    }
}

function Inner() {
    return 10 / 0
}

# ---- traceback(e) on an exception value
try {
    Inner()
} catch e {
    tb = traceback(e)
    Check("traceback(e) renders the report header", tb.contains("Stack trace (most recent call first):"))
    Check("traceback(e) renders the innermost frame", tb.contains("at Inner ("))
    Check("traceback(e) matches e.traceback()", tb == e.traceback())
}

# ---- traceback(e) on a raw thrown value
try {
    throw "plain failure"
} catch e2 {
    tb2 = traceback(e2)
    Check("a raw thrown value records the catch-time chain",
          tb2.contains("Stack trace (most recent call first):") && tb2.contains("at <main> ("))
}

# ---- the raw-value chain persists after the catch block: the same literal
#      (one interned object) still matches, a different literal does not
Check("the caught raw value keeps its chain after the catch block",
      traceback("plain failure").contains("Stack trace (most recent call first):"))
Check("a different literal has no chain", traceback("other text") == "")

# ---- int/float/bool match by value
try {
    throw 404
} catch codeErr {
    Check("an int throw records the chain", traceback(404).contains("Stack trace"))
}
Check("an int matches by value after the catch block", traceback(404).contains("Stack trace"))
Check("a different int has no chain", traceback(405) == "")

# ---- the next raw-value catch replaces the record
try {
    throw "first failure"
} catch firstE {
    Check("the first raw throw has a chain", traceback("first failure").contains("Stack trace"))
}
try {
    throw "second failure"
} catch secondE {
    Check("the second raw throw has a chain", traceback("second failure").contains("Stack trace"))
}
Check("the replaced raw value has no chain", traceback("first failure") == "")

# ---- a raw value that was never thrown has no chain
Check("an unrelated value renders an empty chain", traceback(42) == "")
Check("an unrelated string renders an empty chain", traceback("never thrown") == "")

# ---- dir(e) lists the metadata attributes plus the typed extensions
try {
    Inner()
} catch e3 {
    names = dir(e3)
    Check("dir(e) lists message", names.contains("message"))
    Check("dir(e) lists filename", names.contains("filename"))
    Check("dir(e) lists lineno", names.contains("lineno"))
    Check("dir(e) lists colStart and colLen", names.contains("colStart") && names.contains("colLen"))
    Check("dir(e) lists className", names.contains("className"))
    Check("dir(e) lists stack", names.contains("stack"))
    Check("dir(e) omits attributes the exception does not carry", !names.contains("errno"))
}

# ---- the typed extension attributes appear in dir(e) and read via getattr
import fs
try {
    _ = fs.readFile("definitely/not/existing.al")
} catch e4 {
    Check("dir(e) lists the typed extension attributes",
          dir(e4).contains("path") && dir(e4).contains("errno"))
    Check("getattr reads the typed extension attribute", str(getattr(e4, "path")).endsWith("existing.al"))
}

# ---- hasattr / getattr on exceptions
try {
    Inner()
} catch e5 {
    Check("hasattr finds the metadata attributes",
          hasattr(e5, "message") && hasattr(e5, "stack") && hasattr(e5, "className"))
    Check("hasattr rejects unknown attributes", !hasattr(e5, "nonexistent"))
    Check("getattr reads message", getattr(e5, "message") == "division by zero")
    Check("getattr reads stack as a list", type(getattr(e5, "stack")).name == "list")
    Check("the three-arg getattr returns the default", getattr(e5, "nonexistent", "fallback") == "fallback")
    errored = false
    try {
        getattr(e5, "nonexistent")
    } catch e6 {
        errored = true
    }
    Check("the two-arg getattr raises for unknown attributes", errored)
}

if failCount["n"] == 0 {
    print("traceback builtin and exception reflection: PASS")
} else {
    print("traceback builtin and exception reflection: " + str(failCount["n"]) + " failures")
    assert(false)
}
