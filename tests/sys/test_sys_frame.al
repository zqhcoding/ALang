# Test sys.frame - SPEC 12.3.11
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

# --- sys.frame with non-int arg defaults to depth=0 ---
nonInt = sys.frame("hello")
assert(type(nonInt).name == "dict")
# Should not crash, returns some frame
assert(nonInt.contains("filename"))

# --- sys.frame ignores extra args ---
extra = sys.frame(0, 99)
assert(type(extra).name == "dict")

print("test_sys_frame: PASS")
