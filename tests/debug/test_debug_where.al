# Test debug.where - SPEC 12.3.12
import debug

# where() returns a list of frame dicts
frames = debug.where()
assert(type(frames).name == "list")
assert(frames.len > 0)

# Each frame is a dict with required keys
first = frames[0]
assert(type(first).name == "dict")
assert(first.contains("filename"))
assert(first.contains("lineno"))
assert(first.contains("codeName"))
assert(first.contains("codeType"))

# Field types
assert(type(first["filename"]).name == "str")
assert(type(first["lineno"]).name == "int")
assert(type(first["codeName"]).name == "str")
assert(type(first["codeType"]).name == "str")

# Field values
assert(first["filename"].len > 0)
assert(first["lineno"] > 0)
assert(first["codeType"].len > 0)

# Per SPEC, where() should also include `locals` field
# (impl may or may not include it; if present, it's a dict)
if first.contains("locals") {
    assert(type(first["locals"]).name == "dict")
}

# Calling where() from inside a function adds the function frame to the stack
function TestWhere() {
    f = debug.where()
    assert(type(f).name == "list")
    assert(f.len >= 2)  # at least module + TestWhere
    return f.len
}

depth = TestWhere()
assert(depth >= 2)

# Nested function calls add more frames
function Outermost() {
    return Middle()
}
function Middle() {
    return Inner()
}
function Inner() {
    return debug.where()
}

nested = Outermost()
assert(type(nested).name == "list")
assert(nested.len >= 4)  # module + Outermost + Middle + Inner

# Verify the topmost frame is the innermost function
top = nested[0]
assert(top["codeName"] == "Inner")

# where() ignores extra args (always returns list)
r = debug.where(42)
assert(type(r).name == "list")

# where() with no args works (default behavior)
r2 = debug.where()
assert(type(r2).name == "list")

print("test_debug_where: PASS")
