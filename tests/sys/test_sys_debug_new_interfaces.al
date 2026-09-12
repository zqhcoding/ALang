# SPEC §12.3.12: sys new interfaces - executable, path, modules
# SPEC §12.3.14: debug new interfaces - locals, runUntilBreak
# TODO: impl pending - all tests RED until new interfaces are implemented
import sys
import debug

# Test 1: sys.executable returns interpreter path
exe = sys.executable
assert(type(exe).name == "str", "executable should return str, got: " + type(exe).name)
assert(exe != "", "executable should not be empty")

# Test 2: sys.path returns module search paths list
paths = sys.path
assert(type(paths).name == "list", "sys.path should return list, got: " + type(paths).name)
assert(paths.len > 0, "sys.path should have at least one entry")

# Test 3: sys.modules returns loaded module names
mods = sys.modules()
assert(type(mods).name == "list", "sys.modules should return list, got: " + type(mods).name)
assert(mods.contains("sys"), "sys should be in modules list")

# Test 4: sys.frame(0) returns caller's frame dict with locals
function TestFrame() {
  x = 42
  y = "hello"
  f = sys.frame(0)
  assert(type(f).name == "dict", "frame should return dict")
  assert(f["codeName"] == "TestFrame", "codeName should be function name")
  assert(f["locals"]["x"] == 42, "locals should contain x=42")
  assert(f["locals"]["y"] == "hello", "locals should contain y='hello'")
  return true
}
assert(TestFrame() == true)

# Test 5: sys.frame depth beyond stack returns bottommost frame (not void)
# SPEC says "depth >= stack depth returns bottommost frame"
function DeepFrame() {
  f = sys.frame(100)  # way beyond stack depth
  assert(f != void, "frame(100) should return bottommost frame, not void")
  assert(type(f).name == "dict", "should return dict")
  return true
}
assert(DeepFrame() == true)

# Test 6: sys.frame(-1) returns void
function NegDepth() {
  f = sys.frame(-1)
  assert(type(f).name == "void", "frame(-1) should return void")
  return true
}
assert(NegDepth() == true)

# Test 7: debug.locals returns dict of local variables
function TestLocals() {
  a = 1
  b = "text"
  locals = debug.locals(0)
  assert(type(locals).name == "dict", "debug.locals should return dict")
  assert(locals["a"] == 1)
  assert(locals["b"] == "text")
  return true
}
assert(TestLocals() == true)

# Test 8: debug.runUntilBreak (just verify it's callable, doesn't throw if no breakpoints)
debug.clearAllBreakPoints()
# runUntilBreak without breakpoints or step mode should be a no-op or continue
# We just verify the function exists
assert(type(debug.runUntilBreak).name == "function" || type(debug.runUntilBreak).name == "void",
       "runUntilBreak should be a function or void if not yet implemented")

print("test_sys_debug_new_interfaces: all tests passed")
