# Test sys.setTrace and sys.clearTrace - SPEC 12.3.11
import sys

# --- setTrace installs a callable hook ---
callEvents = []
returnEvents = []
lineEvents = []

function TraceLogger(frame, event, arg) {
    if event == "call" {
        callEvents.append(frame["codeName"])
    }
    if event == "return" {
        returnEvents.append(frame["codeName"])
    }
    if event == "line" {
        lineEvents.append(frame["lineno"])
    }
    return void
}

# setTrace returns void
r = sys.setTrace(TraceLogger)
assert(r == void)

# Trigger some function calls
function Add(a, b) {
    return a + b
}

function Mul(a, b) {
    return a * b
}

x = Add(3, 4)
y = Mul(2, 5)
assert(x == 7)
assert(y == 10)

# clearTrace also returns void
r2 = sys.clearTrace()
assert(r2 == void)

# Verify call events captured both functions
assert(callEvents.contains("Add"))
assert(callEvents.contains("Mul"))

# Verify return events captured both functions
assert(returnEvents.contains("Add"))
assert(returnEvents.contains("Mul"))

# Verify line events fired (positive count)
assert(lineEvents.len > 0)

# --- clearTrace stops all events ---
postClearCount = 0
function CountingTrace(frame, event, arg) {
    extern postClearCount
    postClearCount = postClearCount + 1
    return void
}

sys.setTrace(CountingTrace)
tmp = 1 + 1
eventsDuringActive = postClearCount
assert(eventsDuringActive > 0)

sys.clearTrace()
postClearAfter = postClearCount
z = 5 + 5
assert(postClearCount == postClearAfter)

# --- nested function call tracing ---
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

nestedResult = Outer()
assert(nestedResult == 11)
sys.clearTrace()

assert(nestedCalls.contains("Outer"))
assert(nestedCalls.contains("Inner"))

# --- exception event tracing ---
excEvents = []
function ExcTrace(frame, event, arg) {
    if event == "exception" {
        excEvents.append(frame["codeName"])
    }
    return void
}

sys.setTrace(ExcTrace)

function ThrowingFunc() {
    throw "test exception"
}

try {
    ThrowingFunc()
} catch e {
    # expected
}
sys.clearTrace()

assert(excEvents.contains("ThrowingFunc"))

print("test_sys_trace: PASS")
