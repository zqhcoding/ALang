# debug module contract
# Validates debug module API

import debug

# 12.3.10: debug module import and basic API
# Spec: debug.breakPoint(filename, lineno) sets a breakpoint
debug.breakPoint("test_debug.al", 5)
bpList = debug.breakPoints()
# Spec: debug.breakPoints() returns list of dict with file and lineno keys
assert(bpList.len == 1, "breakpoint list should have 1 entry")
bp0 = bpList[0]
assert(bp0.contains("file"), "breakpoint dict should have 'file' key")
assert(bp0.contains("lineno"), "breakpoint dict should have 'lineno' key")

# Spec: debug.clearBreakPoint(filename, lineno) removes a breakpoint
debug.clearBreakPoint("test_debug.al", 5)
bpList2 = debug.breakPoints()
assert(bpList2.len == 0, "breakpoint list should be empty after clear")

# Spec: debug.clearAllBreakPoints() removes all breakpoints
debug.breakPoint("test_debug.al", 1)
debug.breakPoint("test_debug.al", 10)
assert(debug.breakPoints().len == 2, "should have 2 breakpoints")
debug.clearAllBreakPoints()
assert(debug.breakPoints().len == 0, "should be empty after clearAll")

# Spec: debug.where() returns frame stack list
frameStack = debug.where()
assert(frameStack.len > 0, "frame stack should not be empty")

# Spec: frame dict contains filename, lineno, codeName, codeType, locals
if frameStack.len > 0 {
    frame = frameStack[0]
    assert(frame.contains("filename"), "frame should have filename")
    assert(frame.contains("lineno"), "frame should have lineno")
    assert(frame.contains("codeName"), "frame should have codeName")
    assert(frame.contains("codeType"), "frame should have codeType")
    assert(frame.contains("locals"), "frame should have locals")
}

# Spec: debug.step()/next()/continueExec() set stepping modes
debug.step()       # mode 1: step into
debug.next()       # mode 2: step over
debug.continueExec() # mode 0: continue

# Spec: debug.setHook(func) installs debug callback
# Spec: debug.getHook() returns current callback (void if not set)
hook = debug.getHook()
assert(hook == void, "hook should be void before setHook")

function DummyHook(eventType, filename, lineno) {
    return void
}
debug.setHook(DummyHook)
hook2 = debug.getHook()
assert(hook2 != void, "hook should be set after setHook")

# Spec: debug.clearHook() clears the callback and releases its reference;
# setHook(void) is the equivalent inline form. After the clear the hook
# reads void until something is installed again.
debug.clearHook()
assert(debug.getHook() == void, "hook should be void after clearHook")
debug.setHook(DummyHook)
debug.setHook(void)
assert(debug.getHook() == void, "hook should be void after setHook(void)")
debug.setHook(DummyHook)

# Spec: debug.printExpr(expr) evaluates expression in paused frame context
x = 42
resultX = debug.printExpr("x")
assert(resultX == 42, "printExpr should evaluate 'x' to 42")

y = "hello"
resultY = debug.printExpr("y")
assert(resultY == "hello", "printExpr should evaluate 'y' to 'hello'")

resultExpr = debug.printExpr("x + 8")
assert(resultExpr == 50, "printExpr should evaluate 'x + 8' to 50")

# Clear hook for cleanliness
debug.clearAllBreakPoints()

<: "debug module tests passed!"
