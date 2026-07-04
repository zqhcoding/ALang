#!al
import sys

# Test sys.version and sys.platform
assert(sys.version == "v0.1")
assert(sys.platform == "linux")

# Test sys.setTrace + sys.clearTrace: call/return events
callEvents = []
returnEvents = []

function traceLogger(frame, event, arg) {
    if event == "call" {
        callEvents.append(frame["codeName"])
    }
    if event == "return" {
        returnEvents.append(frame["codeName"])
    }
    return void
}

sys.setTrace(traceLogger)

function add(a, b) {
    return a + b
}

function mul(a, b) {
    return a * b
}

r1 = add(3, 4)
r2 = mul(2, 5)
assert(r1 == 7)
assert(r2 == 10)

sys.clearTrace()

# Verify call events include the called functions
assert(callEvents.contains("add"))
assert(callEvents.contains("mul"))

# Verify return events include the returned functions
assert(returnEvents.contains("add"))
assert(returnEvents.contains("mul"))

# Test line event counting
lineCount = 0
function lineCounter(frame, event, arg) {
    if event == "line" {
        lineCount = lineCount + 1
    }
    return void
}

sys.setTrace(lineCounter)
x = 1 + 2
y = x * 3
sys.clearTrace()

assert(lineCount > 0)

# Test nested function calls
nestedCalls = []
function nestedTrace(frame, event, arg) {
    if event == "call" {
        nestedCalls.append(frame["codeName"])
    }
    return void
}

sys.setTrace(nestedTrace)

function outer() {
    return inner(10)
}

function inner(n) {
    return n + 1
}

r = outer()
assert(r == 11)

sys.clearTrace()
assert(nestedCalls.contains("outer"))
assert(nestedCalls.contains("inner"))

# Test that clearTrace stops all events after being called
# Note: sys.clearTrace() itself is called while trace is active,
# so events from that call may fire before the hook is removed.
# We verify that after clearTrace, no further events fire.
postClearCount = 0
function countingTrace(frame, event, arg) {
    postClearCount = postClearCount + 1
    return void
}

sys.setTrace(countingTrace)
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
