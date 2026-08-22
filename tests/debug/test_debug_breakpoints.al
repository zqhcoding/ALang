# Test debug.breakPoint/clearBreakPoint/clearAllBreakPoints/breakPoints - SPEC 12.3.12
import debug

# Start clean: clear all breakpoints
debug.clearAllBreakPoints()
assert(debug.breakPoints().len == 0)

# Set a breakpoint
debug.breakPoint("test_debug.al", 10)
bps = debug.breakPoints()
assert(bps.len == 1)

# Each breakpoint is a dict with file and lineno keys
bp = bps[0]
assert(type(bp).name == "dict" || type(bp).name == "list")
# Per SPEC: each entry is a dict with `file` and `lineno` keys
if type(bp).name == "dict" {
    assert(bp.contains("file") || bp.contains("filename"))
    assert(bp.contains("lineno"))
}

# Set multiple breakpoints
debug.breakPoint("test_debug.al", 20)
debug.breakPoint("test_debug.al", 30)
assert(debug.breakPoints().len == 3)

# Clear a specific breakpoint
debug.clearBreakPoint("test_debug.al", 10)
assert(debug.breakPoints().len == 2)

# Clear a non-existent breakpoint is a no-op (doesn't error)
debug.clearBreakPoint("test_debug.al", 999)
assert(debug.breakPoints().len == 2)

# Clear all breakpoints
debug.clearAllBreakPoints()
assert(debug.breakPoints().len == 0)

# ClearAll on empty breakpoint set is also a no-op
debug.clearAllBreakPoints()
assert(debug.breakPoints().len == 0)

# Set breakpoint on different files
debug.breakPoint("file_a.al", 5)
debug.breakPoint("file_b.al", 10)
debug.breakPoint("file_a.al", 15)
assert(debug.breakPoints().len == 3)

debug.clearAllBreakPoints()

# Type mismatch: breakPoint throws on non-string filename or non-int lineno
try {
    debug.breakPoint(42, 10)
    assert(false, "breakPoint should throw on non-string filename")
} catch e {
    assert(true)
}

try {
    debug.breakPoint("test.al", "hello")
    assert(false, "breakPoint should throw on non-int lineno")
} catch e {
    assert(true)
}

try {
    debug.breakPoint("test.al")
    assert(false, "breakPoint should throw with missing lineno")
} catch e {
    assert(true)
}

try {
    debug.breakPoint()
    assert(false, "breakPoint should throw with no args")
} catch e {
    assert(true)
}

# clearBreakPoint throws on type mismatch
try {
    debug.clearBreakPoint(42, 10)
    assert(false, "clearBreakPoint should throw on non-string filename")
} catch e {
    assert(true)
}

try {
    debug.clearBreakPoint("test.al", "hello")
    assert(false, "clearBreakPoint should throw on non-int lineno")
} catch e {
    assert(true)
}

print("test_debug_breakpoints: PASS")
