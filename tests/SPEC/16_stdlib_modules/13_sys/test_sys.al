#!al
import sys

# Test sys.version attribute
assert(sys.version == "v0.1")

# Test sys.platform attribute (darwin on macOS, linux on Linux, windows on Windows)
assert(sys.platform == "linux" || sys.platform == "darwin" || sys.platform == "windows")

# Test sys.setTrace and sys.clearTrace
callCount = 0
lineCount = 0
returnCount = 0

function TraceFunc(frame, event, arg) {
    extern callCount
    extern lineCount
    extern returnCount
    if event == "call" {
        callCount = callCount + 1
    }
    if event == "line" {
        lineCount = lineCount + 1
    }
    if event == "return" {
        returnCount = returnCount + 1
    }
    return void
}

sys.setTrace(TraceFunc)

function TestFunc(x) {
    return x * 2
}

result = TestFunc(5)
assert(result == 10)

sys.clearTrace()

# Verify trace events were recorded
assert(callCount >= 1)
assert(returnCount >= 1)
assert(lineCount >= 1)

# Test frame dict structure
frameKeysValid = true
function FrameCheck(frame, event, arg) {
    if event == "call" {
        # Verify frame dict has expected keys
        if frame["filename"] == void { frameKeysValid = false }
        if frame["lineno"] == void { frameKeysValid = false }
        if frame["codeName"] == void { frameKeysValid = false }
        if frame["codeType"] == void { frameKeysValid = false }
    }
    return void
}

sys.setTrace(FrameCheck)
dummy = TestFunc(1)
sys.clearTrace()

assert(frameKeysValid)

<: "PASS: sys module SPEC tests"
