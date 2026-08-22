# Test debug error paths - SPEC 12.3.12
import debug

# --- breakPoint errors ---
try {
    debug.breakPoint(42, 10)
    assert(false, "should throw")
} catch e {
    assert(true)
}

try {
    debug.breakPoint("x", "y")
    assert(false, "should throw")
} catch e {
    assert(true)
}

try {
    debug.breakPoint("x")
    assert(false, "should throw")
} catch e {
    assert(true)
}

try {
    debug.breakPoint()
    assert(false, "should throw")
} catch e {
    assert(true)
}

try {
    debug.breakPoint(void, 10)
    assert(false, "should throw")
} catch e {
    assert(true)
}

try {
    debug.breakPoint("x", void)
    assert(false, "should throw")
} catch e {
    assert(true)
}

# --- clearBreakPoint errors ---
try {
    debug.clearBreakPoint(42, 10)
    assert(false, "should throw")
} catch e {
    assert(true)
}

try {
    debug.clearBreakPoint("x", "y")
    assert(false, "should throw")
} catch e {
    assert(true)
}

try {
    debug.clearBreakPoint("x")
    assert(false, "should throw")
} catch e {
    assert(true)
}

try {
    debug.clearBreakPoint()
    assert(false, "should throw")
} catch e {
    assert(true)
}

# --- clearAllBreakPoints: no errors (always void, accepts any args) ---
assert(debug.clearAllBreakPoints() == void)
assert(debug.clearAllBreakPoints(42) == void)
assert(debug.clearAllBreakPoints("hello") == void)
assert(debug.clearAllBreakPoints(void) == void)

# --- breakPoints: no errors (always returns list, accepts any args) ---
assert(type(debug.breakPoints()).name == "list")
assert(type(debug.breakPoints(42)).name == "list")
assert(type(debug.breakPoints("hello")).name == "list")

# --- where: no errors (always returns list) ---
assert(type(debug.where()).name == "list")
assert(type(debug.where(42)).name == "list")
assert(type(debug.where(void)).name == "list")

# --- step/next/continueExec: no errors (always return void) ---
assert(debug.step() == void)
assert(debug.next() == void)
assert(debug.continueExec() == void)
assert(debug.step(42) == void)
assert(debug.next("hello") == void)
assert(debug.continueExec([1, 2]) == void)

# --- printExpr errors ---
try {
    debug.printExpr(42)
    assert(false, "should throw")
} catch e {
    assert(true)
}

try {
    debug.printExpr(void)
    assert(false, "should throw")
} catch e {
    assert(true)
}

try {
    debug.printExpr([1, 2])
    assert(false, "should throw")
} catch e {
    assert(true)
}

try {
    debug.printExpr()
    assert(false, "should throw")
} catch e {
    assert(true)
}

# --- setHook errors ---
try {
    debug.setHook(42)
    assert(false, "should throw")
} catch e {
    assert(true)
}

try {
    debug.setHook("hello")
    assert(false, "should throw")
} catch e {
    assert(true)
}

try {
    debug.setHook(void)
    assert(false, "should throw")
} catch e {
    assert(true)
}

try {
    debug.setHook(true)
    assert(false, "should throw")
} catch e {
    assert(true)
}

try {
    debug.setHook([1, 2])
    assert(false, "should throw")
} catch e {
    assert(true)
}

try {
    debug.setHook()
    assert(false, "should throw")
} catch e {
    assert(true)
}

# --- getHook: no errors (always returns function or void) ---
assert(debug.getHook() == void)  # no hook set
assert(debug.getHook(42) == void)
assert(debug.getHook("hello") == void)

# Cleanup
debug.clearAllBreakPoints()

print("test_debug_errors: PASS")
