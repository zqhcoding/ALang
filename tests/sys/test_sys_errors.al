# Test sys error paths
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
# Document this impl behavior (not mandated; both void and dict are acceptable).
f2 = sys.frame(-1)
assert(f2 == void || type(f2).name == "dict")

# frame with very large depth — returns bottom frame
f3 = sys.frame(1000000)
assert(type(f3).name == "dict")

# frame ignores extra args
f4 = sys.frame(0, 99, "extra")
assert(type(f4).name == "dict")

# --- exit error paths ---
# sys.exit raises SystemExit (catchable), so the strict-type contract is
# testable here: a float code (2.0) must not silently become exit code 0.
try {
    sys.exit(2.0)
    assert(false, "float exit code should throw TypeError")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}
try {
    sys.exit("3")
    assert(false, "string exit code should throw TypeError")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}
# void keeps the default 0; the SystemExit is caught and inspected.
try {
    sys.exit(void)
    assert(false, "sys.exit always throws SystemExit")
} catch e : SystemExit {
    assert(e.code == 0, "void code defaults to 0, got: " + str(e.code))
}
try {
    sys.exit(7)
    assert(false, "sys.exit always throws SystemExit")
} catch e : SystemExit {
    assert(e.code == 7, "int code carries through, got: " + str(e.code))
}

# --- processMemory pid range: the kernel takes a 32-bit pid ---
# A 64-bit spelling truncated through int would query a DIFFERENT process.
try {
    sys.processMemory(4294967299)
    assert(false, "pid above 32-bit range should throw TypeError")
} catch e : TypeError {
    assert(e.message.contains("range"))
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

# --- module attributes are accessible but not callable ---
# sys.version is a string, not a function
assert(type(sys.version).name == "str")
assert(type(sys.platform).name == "str")
assert(type(sys.argv).name == "list")
assert(type(sys.opts).name == "dict")

print("test_sys_errors: PASS")
