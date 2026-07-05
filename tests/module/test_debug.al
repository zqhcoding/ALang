# Debug module test
import debug

# Test 1: import and basic breakpoint operations
debug.breakPoint("test_debug.al", 10)
bpCount = debug.breakPoints()
assert(bpCount.len == 1, "breakpoint count should be 1")

# Test 2: clear breakpoint
debug.clearBreakPoint("test_debug.al", 10)
bpCount2 = debug.breakPoints()
assert(bpCount2.len == 0, "breakpoint count should be 0 after clear")

# Test 3: set multiple breakpoints
debug.breakPoint("test_debug.al", 1)
debug.breakPoint("test_debug.al", 5)
debug.breakPoint("test_debug.al", 20)
bpList = debug.breakPoints()
assert(bpList.len == 3, "should have 3 breakpoints")

# Test 4: clear all breakpoints
debug.clearAllBreakPoints()
bpList2 = debug.breakPoints()
assert(bpList2.len == 0, "should have 0 breakpoints after clearAll")

# Test 5: where() returns frame stack info
frameStack = debug.where()
assert(frameStack.len > 0, "frame stack should not be empty")

# Test 6: frame info dict structure
frameStack2 = debug.where()
if frameStack2.len > 0 {
    firstFrame = frameStack2[0]
    # Frame dict should contain filename, lineno, codeName, codeType keys
    assert(firstFrame.contains("filename"), "frame should have filename key")
    assert(firstFrame.contains("lineno"), "frame should have lineno key")
    assert(firstFrame.contains("codeName"), "frame should have codeName key")
    assert(firstFrame.contains("codeType"), "frame should have codeType key")
}

# Test 7: step/next/continueExec modes
debug.step()
debug.next()
debug.continueExec()

# Test 8: printExpr — evaluate simple variable in current frame context
x = 42
resultX = debug.printExpr("x")
assert(resultX == 42, "printExpr should evaluate 'x' to 42")

# Test 9: printExpr — evaluate string variable
y = "hello"
resultY = debug.printExpr("y")
assert(resultY == "hello", "printExpr should evaluate 'y' to 'hello'")

# Test 10: printExpr — evaluate complex expression (arithmetic)
resultExpr = debug.printExpr("x + 8")
assert(resultExpr == 50, "printExpr should evaluate 'x + 8' to 50")

# Test 11: setHook/getHook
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

<: "All debug module tests passed!"
