# Test sys error paths - SPEC 12.3.11
import sys

# --- setTrace error paths ---

# setTrace with non-function arg throws RuntimeError
try {
    sys.setTrace(42)
    assert(false, "setTrace should throw on non-function arg")
} catch e {
    msg = str(e)
    assert(msg.contains("function") || msg.contains("expects") || msg.contains("setTrace"))
}

try {
    sys.setTrace("hello")
    assert(false, "setTrace should throw on non-function arg")
} catch e {
    assert(true)
}

try {
    sys.setTrace(void)
    assert(false, "setTrace should throw on non-function arg")
} catch e {
    assert(true)
}

try {
    sys.setTrace(true)
    assert(false, "setTrace should throw on non-function arg")
} catch e {
    assert(true)
}

try {
    sys.setTrace([1, 2])
    assert(false, "setTrace should throw on non-function arg")
} catch e {
    assert(true)
}

# setTrace with no args throws (impl: argc < 1)
try {
    sys.setTrace()
    assert(false, "setTrace should throw with no args")
} catch e {
    assert(true)
}

# --- clearTrace error paths ---

# clearTrace always succeeds (returns void) — accepts any args, no errors
r1 = sys.clearTrace()
assert(r1 == void)
r2 = sys.clearTrace(42)
assert(r2 == void)
r3 = sys.clearTrace("hello")
assert(r3 == void)
r4 = sys.clearTrace(void)
assert(r4 == void)

# --- frame error paths ---

# frame with no args returns frame(0) at the caller (no error)
f1 = sys.frame()
assert(type(f1).name == "dict")

# frame with negative arg — SPEC does not define behavior for negative depth.
# Impl: frameIndex = totalDepth - 1 - skip = totalDepth (out of bounds) -> returns void.
# Document this impl behavior (not SPEC-mandated; both void and dict are acceptable).
f2 = sys.frame(-1)
assert(f2 == void || type(f2).name == "dict")

# frame with very large depth — returns bottom frame
f3 = sys.frame(1000000)
assert(type(f3).name == "dict")

# frame ignores extra args
f4 = sys.frame(0, 99, "extra")
assert(type(f4).name == "dict")

# --- exit error paths ---
# exit() actually terminates the process, so we can't test it here directly.
# Per impl: non-int arg defaults to code 0, missing arg defaults to 0.
# These would terminate the test, so we skip direct testing.

# --- module attributes are accessible but not callable ---
# sys.version is a string, not a function
assert(type(sys.version).name == "str")
assert(type(sys.platform).name == "str")
assert(type(sys.argv).name == "list")
assert(type(sys.opts).name == "dict")

print("test_sys_errors: PASS")
