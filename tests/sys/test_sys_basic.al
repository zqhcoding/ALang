#!al
import sys

# Test sys.version and sys.platform
assert(sys.version == "v0.1")
assert(sys.platform == "linux" || sys.platform == "darwin" || sys.platform == "windows")

# Test sys.setTrace + sys.clearTrace: call/return events
callEvents = []
returnEvents = []

function TraceLogger(frame, event, arg) {
    if event == "call" {
        callEvents.append(frame["codeName"])
    }
    if event == "return" {
        returnEvents.append(frame["codeName"])
    }
    return void
}

sys.setTrace(TraceLogger)

function Add(a, b) {
    return a + b
}

function Mul(a, b) {
    return a * b
}

r1 = Add(3, 4)
r2 = Mul(2, 5)
assert(r1 == 7)
assert(r2 == 10)

sys.clearTrace()

# Verify call events include the called functions
assert(callEvents.contains("Add"))
assert(callEvents.contains("Mul"))

# Verify return events include the returned functions
assert(returnEvents.contains("Add"))
assert(returnEvents.contains("Mul"))

# Test line event counting
lineCount = 0
function LineCounter(frame, event, arg) {
    extern lineCount
    if event == "line" {
        lineCount = lineCount + 1
    }
    return void
}

sys.setTrace(LineCounter)
x = 1 + 2
y = x * 3
sys.clearTrace()

assert(lineCount > 0)

# Test nested function calls
nestedCalls = []
function NestedTrace(frame, event, arg) {
    if event == "call" {
        nestedCalls.append(frame["codeName"])
    }
    return void
}

sys.setTrace(NestedTrace)

function Outer() {
    return Inner(10)
}

function Inner(n) {
    return n + 1
}

r = Outer()
assert(r == 11)

sys.clearTrace()
assert(nestedCalls.contains("Outer"))
assert(nestedCalls.contains("Inner"))

# Test sys.frame() — stack frame introspection
assert(sys.frame != void)

# sys.frame(0) returns the immediate caller
function TestFrame() {
    f0 = sys.frame(0)
    # f0 should be TestFrame itself
    assert(f0["codeName"] == "TestFrame")
    assert(f0["lineno"] >= 0)

    # sys.frame(1) returns the caller of TestFrame
    f1 = sys.frame(1)
    assert(f1["codeName"] != void)
}

TestFrame()

# sys.frame with skip beyond available frames should return bottom-most frame
deep = sys.frame(100)
assert(deep != void)
assert(deep["filename"] != "")

# sys.frame() with no arg defaults to depth=0
function TestFrameDefault() {
    f = sys.frame()
    assert(f["codeName"] == "TestFrameDefault")
}
TestFrameDefault()

# Test that clearTrace stops all events after being called
# Note: sys.clearTrace() itself is called while trace is active,
# so events from that call may fire before the hook is removed.
# We verify that after clearTrace, no further events fire.
postClearCount = 0
function CountingTrace(frame, event, arg) {
    extern postClearCount
    postClearCount = postClearCount + 1
    return void
}

sys.setTrace(CountingTrace)
# Execute some code while trace is active
tmp = 1 + 1
eventsDuringActive = postClearCount
assert(eventsDuringActive > 0)

sys.clearTrace()
# After clearing, no more events should fire
postClearAfter = postClearCount
z = 5 + 5
assert(postClearCount == postClearAfter)

<: "PASS: sys module comprehensive tests\n"
