# SPEC test: 12.3.10 debug module
# Validates debug module API per A_LANG_SPECIFICATION.md section 12.3.10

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

function dummyHook(eventType, filename, lineno) {
    return void
}
debug.setHook(dummyHook)
hook2 = debug.getHook()
assert(hook2 != void, "hook should be set after setHook")

# Clear hook for cleanliness
debug.clearAllBreakPoints()

<: "SPEC 12.3.10 debug module tests passed!"
