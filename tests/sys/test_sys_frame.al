# Test sys.frame
import sys

# --- sys.frame(depth) returns dict with frame info ---

# Top-level call: frame(0) returns the module-level frame
f0 = sys.frame(0)
assert(type(f0).name == "dict")
assert(f0.contains("filename"))
assert(f0.contains("lineno"))
assert(f0.contains("codeName"))
assert(f0.contains("codeType"))

# Field types
assert(type(f0["filename"]).name == "str")
assert(type(f0["lineno"]).name == "int")
assert(type(f0["codeName"]).name == "str")
assert(type(f0["codeType"]).name == "str")

# Field values
assert(f0["filename"].len > 0)
assert(f0["lineno"] >= 0)
assert(f0["codeName"].len >= 0)
assert(f0["codeType"].len > 0)

# codeType for module-level should be "module"
assert(f0["codeType"] == "module")

# --- sys.frame from inside a function returns the function's frame ---
function TestFrame() {
    # frame(0) should return TestFrame's frame
    ff = sys.frame(0)
    assert(type(ff).name == "dict")
    assert(ff["codeName"] == "TestFrame")
    assert(ff["codeType"] == "function")
    assert(ff["lineno"] > 0)
    return ff
}

result = TestFrame()
assert(result["codeName"] == "TestFrame")

# --- sys.frame(1) returns the caller's frame ---
function Inner() {
    caller = sys.frame(1)
    assert(type(caller).name == "dict")
    return caller["codeName"]
}

function Outer() {
    return Inner()
}

callerName = Outer()
assert(callerName == "Outer")

# --- sys.frame() with no arg defaults to depth=0 ---
function TestFrameDefault() {
    fd = sys.frame()
    assert(type(fd).name == "dict")
    assert(fd["codeName"] == "TestFrameDefault")
}

TestFrameDefault()

# --- sys.frame(depth) with depth >= stack depth returns bottom frame ---
deep = sys.frame(100)
assert(type(deep).name == "dict")
assert(deep.contains("filename"))

# --- sys.frame with non-int arg throws TypeError ---
try {
  nonInt = sys.frame("hello")
  assert(false)
} catch e : TypeError {
}

# --- sys.frame ignores extra args ---
extra = sys.frame(0, 99)
assert(type(extra).name == "dict")

# --- 64-bit depth spellings must not truncate through int ---
# 2^31 truncated to int wraps to a negative depth (void today); the
# documented contract clamps any depth past the bottom to the bottom frame.
deep2pow31 = sys.frame(2147483648)
assert(type(deep2pow31).name == "dict", "2^31 depth clamps to the bottom frame, not void")
assert(deep2pow31.contains("filename"))
# 2^32 truncated to int wraps to 0 (the top frame); it must clamp to the
# bottom frame like any other out-of-stack depth.
deep2pow32 = sys.frame(4294967296)
assert(type(deep2pow32).name == "dict", "2^32 depth clamps to the bottom frame")
# A negative 64-bit spelling stays void (same contract as small negatives).
assert(sys.frame(-2147483648) == void, "negative 64-bit depth returns void")

print("test_sys_frame: PASS")
